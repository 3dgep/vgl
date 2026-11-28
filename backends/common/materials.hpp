// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeremiah van Oosten
//
// Surface materials on the CPU (design document, section 7.7; vgl_material in vgl/render.h),
// shared by the backends: checking a host's materials, packing them into the vec4s their
// shaders take (materials.glsl), the detail textures' mip levels, and each tile's offset into
// the detail's repeats.
//
// The detail is mapped by the position along the ECEF axes, in three planar projections. A
// float cannot hold an ECEF position to the millimetre, so each tile's centre is reduced on the
// CPU, in double precision, modulo the far detail's period, which is 8 near periods; the shader
// adds the vertex's position relative to the centre. Neighbouring tiles' offsets then differ by
// whole periods of both, so the detail runs on across their edges without seams, at any level.

#ifndef VGL_BACKENDS_MATERIALS_HPP
#define VGL_BACKENDS_MATERIALS_HPP

#include <vgl/render.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace vgl::backends
{

// The vec4s a material takes in the shaders.
inline constexpr std::uint32_t material_vec4s = 3;
// The far detail's period, in near periods.
inline constexpr double far_detail_scale = 8.0;

// The materials as the shaders take them.
struct material_set
{
    std::uint32_t count = 0;
    std::array<float, std::size_t{4} * material_vec4s * VGL_MATERIAL_COUNT_MAX> params{};
    double period = VGL_DETAIL_PERIOD_DEFAULT;
    std::uint32_t detail_size = 0;
    std::uint32_t detail_count = 0;
};

// Checks a host's materials. Returns null if they are valid, or what is wrong.
[[nodiscard]] inline const char* materials_check(const vgl_materials_info& info)
{
    if (info.material_count > VGL_MATERIAL_COUNT_MAX)
    {
        return "info->material_count is above VGL_MATERIAL_COUNT_MAX";
    }
    if (info.material_count != 0 &&
        (info.materials == nullptr || info.material_size < sizeof(vgl_material)))
    {
        return "info->materials is null, or info->material_size is below sizeof(vgl_material)";
    }
    const std::uint32_t n = info.detail_size;
    if (info.detail_count > VGL_DETAIL_LAYER_COUNT_MAX ||
        (info.detail_count != 0 && (info.details == nullptr || n < VGL_DETAIL_SIZE_MIN ||
                                    n > VGL_DETAIL_SIZE_MAX || (n & (n - 1)) != 0)))
    {
        return "the detail textures are invalid: at most VGL_DETAIL_LAYER_COUNT_MAX layers, "
               "with pixels, of a power of two from VGL_DETAIL_SIZE_MIN to VGL_DETAIL_SIZE_MAX";
    }
    if (!std::isfinite(info.detail_period) || info.detail_period < 0.0)
    {
        return "info->detail_period is negative or not finite";
    }
    for (std::uint32_t i = 0; i < info.material_count; ++i)
    {
        vgl_material m{};
        std::memcpy(&m,
                    reinterpret_cast<const std::uint8_t*>(info.materials) +
                        std::size_t{i} * info.material_size,
                    sizeof(m));
        const bool finite = std::isfinite(m.color[0]) && std::isfinite(m.color[1]) &&
                            std::isfinite(m.color[2]) && std::isfinite(m.detail_strength) &&
                            !std::isnan(m.min_height) && !std::isnan(m.max_height) &&
                            std::isfinite(m.height_blend) && !std::isnan(m.min_slope) &&
                            !std::isnan(m.max_slope) && std::isfinite(m.slope_blend);
        if (!finite || m.height_blend < 0.0f || m.slope_blend < 0.0f ||
            (m.detail_layer != VGL_MATERIAL_NO_DETAIL && m.detail_layer >= info.detail_count))
        {
            return "a material is invalid: values that are not numbers, a negative blend, or a "
                   "detail layer that the detail textures do not have";
        }
    }
    return nullptr;
}

// Packs checked materials for the shaders: per material, its colour and detail strength; its
// heights, height blend and detail layer, -1 for none; and its slopes and slope blend.
[[nodiscard]] inline material_set materials_pack(const vgl_materials_info& info)
{
    material_set set;
    set.count = info.material_count;
    set.period = info.detail_period > 0.0 ? info.detail_period : VGL_DETAIL_PERIOD_DEFAULT;
    set.detail_size = info.detail_count != 0 ? info.detail_size : 0;
    set.detail_count = info.detail_count;
    for (std::uint32_t i = 0; i < info.material_count; ++i)
    {
        vgl_material m{};
        std::memcpy(&m,
                    reinterpret_cast<const std::uint8_t*>(info.materials) +
                        std::size_t{i} * info.material_size,
                    sizeof(m));
        float* p = set.params.data() + std::size_t{4} * material_vec4s * i;
        const float layer =
            m.detail_layer == VGL_MATERIAL_NO_DETAIL ? -1.0f : static_cast<float>(m.detail_layer);
        // Infinite bounds become large finite ones, which every shader language takes.
        const auto bound = [](float v) { return std::clamp(v, -1.0e9f, 1.0e9f); };
        const std::array<float, 12> values = {m.color[0],
                                              m.color[1],
                                              m.color[2],
                                              std::clamp(m.detail_strength, 0.0f, 1.0f),
                                              bound(m.min_height),
                                              bound(m.max_height),
                                              m.height_blend,
                                              layer,
                                              bound(m.min_slope),
                                              bound(m.max_slope),
                                              m.slope_blend,
                                              0.0f};
        std::copy(values.begin(), values.end(), p);
    }
    return set;
}

// The mip levels of square detail layers of size pixels: size, size / 2, ... down to 1.
[[nodiscard]] inline std::uint32_t detail_level_count(std::uint32_t size)
{
    std::uint32_t count = 1;
    while ((size >> (count - 1)) > 1)
    {
        ++count;
    }
    return count;
}

// Bytes of every layer at every level, level after level, each level's layers one after another,
// as a texture array takes them.
[[nodiscard]] inline std::size_t detail_bytes(std::uint32_t size, std::uint32_t layers)
{
    std::size_t bytes = 0;
    for (std::uint32_t k = 0; k < detail_level_count(size); ++k)
    {
        const std::size_t s = size >> k;
        bytes += s * s * layers;
    }
    return bytes;
}

// Where level k starts in detail_bytes's layout.
[[nodiscard]] inline std::size_t
detail_level_offset(std::uint32_t size, std::uint32_t layers, std::uint32_t level)
{
    std::size_t offset = 0;
    for (std::uint32_t k = 0; k < level; ++k)
    {
        const std::size_t s = size >> k;
        offset += s * s * layers;
    }
    return offset;
}

// Fills out (detail_bytes long) with the layers and each level below them, as the average of the
// four pixels of the level above: the layers tile, so every level does.
inline void detail_levels_build(const std::uint8_t* layers_in,
                                std::uint32_t size,
                                std::uint32_t layers,
                                std::uint8_t* out)
{
    std::copy_n(layers_in, std::size_t{size} * size * layers, out);
    for (std::uint32_t k = 1; k < detail_level_count(size); ++k)
    {
        const std::size_t above = size >> (k - 1);
        const std::size_t s = size >> k;
        const std::uint8_t* from = out + detail_level_offset(size, layers, k - 1);
        std::uint8_t* to = out + detail_level_offset(size, layers, k);
        for (std::size_t l = 0; l < layers; ++l)
        {
            for (std::size_t y = 0; y < s; ++y)
            {
                for (std::size_t x = 0; x < s; ++x)
                {
                    const std::uint8_t* q = from + l * above * above + 2 * y * above + 2 * x;
                    const unsigned sum = unsigned{q[0]} + unsigned{q[1]} + unsigned{q[above]} +
                                         unsigned{q[above + 1]};
                    to[l * s * s + y * s + x] = static_cast<std::uint8_t>((sum + 2u) / 4u);
                }
            }
        }
    }
}

// A tile's offset into the detail's repeats: its centre along the ECEF axes, reduced modulo the
// far period in double precision.
[[nodiscard]] inline std::array<float, 3> detail_offset(const vgl_dvec3& centre, double period)
{
    const double far = period * far_detail_scale;
    const auto reduce = [&](double v) {
        const double r = std::fmod(v, far);
        return static_cast<float>(r < 0.0 ? r + far : r);
    };
    return {reduce(centre.x), reduce(centre.y), reduce(centre.z)};
}

} // namespace vgl::backends

#endif // VGL_BACKENDS_MATERIALS_HPP
