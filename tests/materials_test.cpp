// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeremiah van Oosten
//
// Tests of the surface materials' CPU side that the backends share (backends/common/
// materials.hpp): checking and packing a host's materials, the detail textures' mip levels,
// and the tiles' offsets into the detail's repeats.

#include "backends/common/materials.hpp"
#include "vgl_test.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

using namespace vgl::backends;

namespace
{

vgl_material plain_material()
{
    vgl_material m{};
    m.color[0] = 0.5f;
    m.color[1] = 0.4f;
    m.color[2] = 0.3f;
    m.detail_strength = 0.5f;
    m.min_height = -std::numeric_limits<float>::infinity();
    m.max_height = 1000.0f;
    m.height_blend = 100.0f;
    m.detail_layer = 1;
    m.min_slope = 0.0f;
    m.max_slope = 30.0f;
    m.slope_blend = 5.0f;
    return m;
}

vgl_materials_info info_of(const vgl_material* materials,
                           std::uint32_t count,
                           const std::vector<std::uint8_t>& details,
                           std::uint32_t size,
                           std::uint32_t layers)
{
    vgl_materials_info info{};
    info.struct_size = sizeof(info);
    info.material_count = count;
    info.materials = materials;
    info.material_size = sizeof(vgl_material);
    info.detail_size = size;
    info.detail_count = layers;
    info.details = details.data();
    return info;
}

} // namespace

TEST_CASE(materials_are_checked)
{
    const std::vector<std::uint8_t> details(std::size_t{8} * 8 * 2, 128);
    std::array<vgl_material, VGL_MATERIAL_COUNT_MAX + 1> m{};
    m.fill(plain_material());
    const vgl_materials_info valid = info_of(m.data(), 2, details, 8, 2);
    CHECK(materials_check(valid) == nullptr);

    vgl_materials_info info = valid;
    info.material_count = VGL_MATERIAL_COUNT_MAX + 1;
    CHECK(materials_check(info) != nullptr);
    info = valid;
    info.material_size = sizeof(vgl_material) - 4;
    CHECK(materials_check(info) != nullptr);
    info = valid;
    info.detail_size = 12; // Not a power of two.
    CHECK(materials_check(info) != nullptr);
    info = valid;
    info.detail_size = 2; // Below VGL_DETAIL_SIZE_MIN.
    CHECK(materials_check(info) != nullptr);
    info = valid;
    info.details = nullptr;
    CHECK(materials_check(info) != nullptr);
    info = valid;
    info.detail_period = -1.0;
    CHECK(materials_check(info) != nullptr);

    // A detail layer the textures lack, a negative blend, and a colour that is not a number.
    m[1].detail_layer = 2;
    CHECK(materials_check(valid) != nullptr);
    m[1] = plain_material();
    m[1].slope_blend = -1.0f;
    CHECK(materials_check(valid) != nullptr);
    m[1] = plain_material();
    m[1].color[2] = std::numeric_limits<float>::quiet_NaN();
    CHECK(materials_check(valid) != nullptr);
    m[1] = plain_material();
    m[1].detail_layer = VGL_MATERIAL_NO_DETAIL;
    CHECK(materials_check(valid) == nullptr);

    // No materials and no detail is a removal.
    vgl_materials_info none{};
    none.struct_size = sizeof(none);
    CHECK(materials_check(none) == nullptr);
}

TEST_CASE(materials_are_packed_for_the_shaders)
{
    const std::vector<std::uint8_t> details(std::size_t{8} * 8 * 2, 128);
    std::array<vgl_material, 2> m{plain_material(), plain_material()};
    m[1].detail_layer = VGL_MATERIAL_NO_DETAIL;
    m[1].max_slope = std::numeric_limits<float>::infinity();
    const material_set set = materials_pack(info_of(m.data(), 2, details, 8, 2));
    CHECK_EQ(set.count, 2u);
    CHECK_EQ(set.period, VGL_DETAIL_PERIOD_DEFAULT);
    CHECK_EQ(set.detail_size, 8u);
    const float* a = set.params.data();
    CHECK_EQ(a[0], 0.5f);
    CHECK_EQ(a[3], 0.5f);    // The detail strength.
    CHECK_EQ(a[4], -1.0e9f); // An infinite bound, finite.
    CHECK_EQ(a[5], 1000.0f);
    CHECK_EQ(a[7], 1.0f);  // The detail layer.
    CHECK_EQ(a[10], 5.0f); // The slope blend.
    const float* b = a + 12;
    CHECK_EQ(b[7], -1.0f); // No detail.
    CHECK_EQ(b[9], 1.0e9f);
}

TEST_CASE(detail_levels_average_and_tile)
{
    CHECK_EQ(detail_level_count(1), 1u);
    CHECK_EQ(detail_level_count(256), 9u);
    CHECK_EQ(detail_bytes(4, 2), std::size_t{(16 + 4 + 1) * 2});
    CHECK_EQ(detail_level_offset(4, 2, 2), std::size_t{(16 + 4) * 2});

    // Two layers of 4 x 4: a checker of 2 x 2 squares, and constant 10.
    std::vector<std::uint8_t> layers(32);
    for (std::size_t y = 0; y < 4; ++y)
    {
        for (std::size_t x = 0; x < 4; ++x)
        {
            layers[y * 4 + x] = ((x / 2 + y / 2) % 2) != 0 ? 200 : 0;
            layers[16 + y * 4 + x] = 10;
        }
    }
    std::vector<std::uint8_t> out(detail_bytes(4, 2));
    detail_levels_build(layers.data(), 4, 2, out.data());
    CHECK(std::equal(layers.begin(), layers.end(), out.begin()));
    const std::uint8_t* level1 = out.data() + detail_level_offset(4, 2, 1);
    CHECK_EQ(level1[0], 0); // A square of the checker.
    CHECK_EQ(level1[1], 200);
    CHECK_EQ(level1[4], 10); // The second layer.
    const std::uint8_t* level2 = out.data() + detail_level_offset(4, 2, 2);
    CHECK_EQ(level2[0], 100); // The checker's average.
    CHECK_EQ(level2[1], 10);
}

TEST_CASE(detail_offsets_run_on_across_tiles)
{
    // The detail's coordinate of a point is a tile's offset plus the point's position relative
    // to the tile's centre: for two tiles, it differs by whole far periods, at any distance
    // from the Earth's centre, so the detail runs on across their shared edge.
    const double period = 3.0;
    const double far = period * far_detail_scale;
    const vgl_dvec3 a{4321987.123456, -1234567.891011, 4567890.987654};
    const vgl_dvec3 b{a.x + 123.456789, a.y - 98.7654321, a.z + 45.6789012};
    const vgl_dvec3 p{a.x + 61.7, a.y - 49.3, a.z + 22.8}; // On the edge between them.
    const std::array<float, 3> oa = detail_offset(a, period);
    const std::array<float, 3> ob = detail_offset(b, period);
    const std::array<double, 3> pa = {p.x - a.x, p.y - a.y, p.z - a.z};
    const std::array<double, 3> pb = {p.x - b.x, p.y - b.y, p.z - b.z};
    for (std::size_t k = 0; k < 3; ++k)
    {
        CHECK(oa[k] >= 0.0f && oa[k] < static_cast<float>(far));
        // As the shader adds them, in float.
        const double ca = static_cast<double>(oa[k] + static_cast<float>(pa[k]));
        const double cb = static_cast<double>(ob[k] + static_cast<float>(pb[k]));
        const double periods = (ca - cb) / far;
        CHECK_NEAR(periods, std::round(periods), 1e-5);
    }
    // Negative coordinates reduce into the same range.
    const std::array<float, 3> on = detail_offset({-1.0, -far - 1.0, -0.0}, period);
    CHECK_NEAR(on[0], far - 1.0, 1e-5);
    CHECK_NEAR(on[1], far - 1.0, 1e-5);
    CHECK_EQ(on[2], 0.0f);
}
