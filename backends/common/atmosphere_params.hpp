// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeremiah van Oosten
//
// A planet's atmosphere on the CPU (vgl_atmosphere in vgl/render.h; design document, section
// 7.7), shared by the backends: checking a host's, and packing it into the six vec4s that the
// shaders take (atmosphere.glsl, vgl_atmosphere_set), in kilometres, with the transmittance of
// the sunlight with the sun overhead at the ground, which the terrain's lighting divides by.

#ifndef VGL_BACKENDS_ATMOSPHERE_PARAMS_HPP
#define VGL_BACKENDS_ATMOSPHERE_PARAMS_HPP

#include <vgl/render.h>

#include <array>
#include <cmath>
#include <cstddef>

namespace vgl::backends
{

// The atmosphere as the shaders take it: per vec4, the air's scattering and scale height; the
// ozone's absorption and the haze's scattering; the haze's extinction, scale height and
// asymmetry, and the atmosphere's height; the ozone layer's centre and width; the zenith
// transmittance; and the sun's colour. Per kilometre and in kilometres.
using atmosphere_params = std::array<float, 24>;

// The atmosphere's vec4s in a buffer.
inline constexpr std::size_t atmosphere_vec4s = 6;

// Checks a host's atmosphere. Returns null if it is valid, or what is wrong.
[[nodiscard]] inline const char* atmosphere_check(const vgl_atmosphere& a)
{
    const auto non_negative = [](double v) { return std::isfinite(v) && v >= 0.0; };
    const auto positive = [](double v) { return std::isfinite(v) && v > 0.0; };
    for (std::size_t k = 0; k < 3; ++k)
    {
        if (!non_negative(a.rayleigh_scattering[k]) || !non_negative(a.ozone_absorption[k]) ||
            !non_negative(a.sun_color[k]))
        {
            return "the atmosphere's scattering, absorption or sun colour is negative or not "
                   "finite";
        }
    }
    if (!positive(a.height) || !positive(a.rayleigh_scale_height) ||
        !positive(a.mie_scale_height) || !positive(a.ozone_width) || !std::isfinite(a.ozone_centre))
    {
        return "the atmosphere's height, scale heights or ozone layer's width is not above 0, "
               "or the ozone layer's centre is not finite";
    }
    if (!non_negative(a.mie_scattering) || !non_negative(a.mie_extinction) ||
        a.mie_extinction < a.mie_scattering || !std::isfinite(a.mie_asymmetry) ||
        std::fabs(a.mie_asymmetry) >= 1.0)
    {
        return "the atmosphere's haze is invalid: extinction below its scattering, or an "
               "asymmetry outside -1 to 1";
    }
    return nullptr;
}

// The transmittance of light straight down through a checked atmosphere to the ground, per
// channel: the extinction integrated over the height, by the midpoint rule.
[[nodiscard]] inline std::array<double, 3> zenith_transmittance(const vgl_atmosphere& a)
{
    constexpr int steps = 2000;
    const double dh = a.height / steps;
    std::array<double, 3> optical{};
    for (int i = 0; i < steps; ++i)
    {
        const double h = (i + 0.5) * dh;
        const double air = std::exp(-h / a.rayleigh_scale_height);
        const double haze = std::exp(-h / a.mie_scale_height);
        const double ozone = std::fmax(1.0 - std::fabs(h - a.ozone_centre) / a.ozone_width, 0.0);
        for (std::size_t k = 0; k < 3; ++k)
        {
            optical[k] += (a.rayleigh_scattering[k] * air + a.mie_extinction * haze +
                           a.ozone_absorption[k] * ozone) *
                          dh;
        }
    }
    return {std::exp(-optical[0]), std::exp(-optical[1]), std::exp(-optical[2])};
}

// Packs a checked atmosphere for the shaders.
[[nodiscard]] inline atmosphere_params atmosphere_pack(const vgl_atmosphere& a)
{
    const auto per_km = [](double v) { return static_cast<float>(v * 1e3); };
    const auto km = [](double v) { return static_cast<float>(v * 1e-3); };
    const std::array<double, 3> zenith = zenith_transmittance(a);
    return {per_km(a.rayleigh_scattering[0]),
            per_km(a.rayleigh_scattering[1]),
            per_km(a.rayleigh_scattering[2]),
            km(a.rayleigh_scale_height),
            per_km(a.ozone_absorption[0]),
            per_km(a.ozone_absorption[1]),
            per_km(a.ozone_absorption[2]),
            per_km(a.mie_scattering),
            per_km(a.mie_extinction),
            km(a.mie_scale_height),
            static_cast<float>(a.mie_asymmetry),
            km(a.height),
            km(a.ozone_centre),
            km(a.ozone_width),
            0.0f,
            0.0f,
            static_cast<float>(zenith[0]),
            static_cast<float>(zenith[1]),
            static_cast<float>(zenith[2]),
            0.0f,
            static_cast<float>(a.sun_color[0]),
            static_cast<float>(a.sun_color[1]),
            static_cast<float>(a.sun_color[2]),
            0.0f};
}

// The Earth's atmosphere, packed: the backends' default.
[[nodiscard]] inline atmosphere_params earth_atmosphere()
{
    vgl_atmosphere a{};
    a.struct_size = sizeof(a);
    static_cast<void>(vgl_atmosphere_earth_get(&a));
    return atmosphere_pack(a);
}

} // namespace vgl::backends

#endif // VGL_BACKENDS_ATMOSPHERE_PARAMS_HPP
