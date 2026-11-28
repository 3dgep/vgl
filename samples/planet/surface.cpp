// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeremiah van Oosten

#include "surface.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace planet
{

namespace
{

// Pixels along a side of each detail texture, and its layers.
constexpr std::uint32_t detail_size = 256;
enum detail_layer : std::uint32_t
{
    rock_detail,
    grass_detail,
    sand_detail,
    snow_detail,
    detail_layers,
};

std::uint32_t hash(std::uint32_t x, std::uint32_t y, std::uint32_t seed)
{
    std::uint32_t h = x * 0x8da6b343u ^ y * 0xd8163841u ^ seed * 0xcb1ab31fu;
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    h *= 0x297a2d39u;
    h ^= h >> 15;
    return h;
}

// Value noise with cells cells along a side, which repeats over the texture, at a point in
// texture coordinates from 0 to 1: about -1 to 1.
double tile_noise(double u, double v, std::uint32_t cells, std::uint32_t seed)
{
    const double x = u * cells;
    const double y = v * cells;
    const double fx = std::floor(x);
    const double fy = std::floor(y);
    const auto ix = static_cast<std::uint32_t>(fx) % cells;
    const auto iy = static_cast<std::uint32_t>(fy) % cells;
    const std::uint32_t jx = (ix + 1) % cells;
    const std::uint32_t jy = (iy + 1) % cells;
    const auto value = [&](std::uint32_t a, std::uint32_t b) {
        return static_cast<double>(hash(a, b, seed) >> 8) / static_cast<double>(1u << 23) - 1.0;
    };
    const double sx = x - fx;
    const double sy = y - fy;
    const double tx = sx * sx * (3.0 - 2.0 * sx);
    const double ty = sy * sy * (3.0 - 2.0 * sy);
    const double top = value(ix, iy) + (value(jx, iy) - value(ix, iy)) * tx;
    const double bottom = value(ix, jy) + (value(jx, jy) - value(ix, jy)) * tx;
    return top + (bottom - top) * ty;
}

// Octaves of tileable noise from first cells up, each with gain times the one before.
double tile_fbm(
    double u, double v, std::uint32_t first, std::uint32_t octaves, double gain, std::uint32_t seed)
{
    double sum = 0.0;
    double amplitude = 1.0;
    double total = 0.0;
    for (std::uint32_t i = 0; i < octaves; ++i)
    {
        sum += amplitude * tile_noise(u, v, first << i, seed + i);
        total += amplitude;
        amplitude *= gain;
    }
    return sum / total;
}

// A detail texture's brightness at a point, about -1 to 1 before contrast.
double detail_value(std::uint32_t layer, double u, double v)
{
    switch (layer)
    {
    case rock_detail:
    {
        // Grainy rock, with dark cracks where a coarser noise crosses zero.
        const double grain = tile_fbm(u, v, 4, 6, 0.6, 11);
        const double crack = 1.0 - std::min(std::fabs(tile_fbm(u, v, 3, 3, 0.5, 31)) * 9.0, 1.0);
        return 0.8 * grain - 0.9 * crack;
    }
    case grass_detail:
    {
        // Fine blades over patches.
        return 0.55 * tile_noise(u, v, 128, 41) + 0.25 * tile_noise(u, v, 64, 42) +
               0.45 * tile_fbm(u, v, 4, 3, 0.5, 43);
    }
    case sand_detail:
    {
        // Ripples, bent by noise, and fine grain.
        const double bend = tile_fbm(u, v, 2, 2, 0.5, 51);
        const double ripple = std::sin(6.283185307179586 * (8.0 * v + 1.5 * bend + 2.0 * u));
        return 0.35 * ripple + 0.35 * tile_noise(u, v, 128, 52);
    }
    default:
        // Snow: faint drifts.
        return 0.6 * tile_fbm(u, v, 2, 5, 0.55, 61);
    }
}

} // namespace

std::array<atmosphere_choice, 3> atmospheres()
{
    vgl_atmosphere earth{};
    earth.struct_size = sizeof(earth);
    static_cast<void>(vgl_atmosphere_earth_get(&earth));

    // Thin air, dust about as thick as Mars's (an optical depth of about 0.4), and an absorber in
    // the lowest kilometres, in the ozone layer's terms, which takes out blue: the light that
    // reaches the ground, and the sky, turn butterscotch.
    vgl_atmosphere dusty = earth;
    dusty.height = 60000.0;
    dusty.rayleigh_scattering[0] = 0.4e-6;
    dusty.rayleigh_scattering[1] = 0.9e-6;
    dusty.rayleigh_scattering[2] = 2.0e-6;
    dusty.rayleigh_scale_height = 11000.0;
    dusty.mie_scattering = 40.0e-6;
    dusty.mie_extinction = 44.0e-6;
    dusty.mie_scale_height = 9000.0;
    dusty.mie_asymmetry = 0.45; // Broadly: single scattering leaves the sky dark away from the sun.
    dusty.ozone_absorption[0] = 1.5e-6;
    dusty.ozone_absorption[1] = 5.0e-6;
    dusty.ozone_absorption[2] = 12.0e-6;
    dusty.ozone_centre = 0.0;
    dusty.ozone_width = 20000.0;
    dusty.sun_color[0] = 1.0;
    dusty.sun_color[1] = 0.97;
    dusty.sun_color[2] = 0.92;

    // Dense air that scatters green most, under a whiter sun, with little haze.
    vgl_atmosphere thick = earth;
    thick.height = 150000.0;
    thick.rayleigh_scattering[0] = 12.0e-6;
    thick.rayleigh_scattering[1] = 30.0e-6;
    thick.rayleigh_scattering[2] = 22.0e-6;
    thick.rayleigh_scale_height = 12000.0;
    thick.mie_scattering = 2.0e-6;
    thick.mie_extinction = 2.2e-6;
    thick.ozone_absorption[0] = 0.0;
    thick.ozone_absorption[1] = 0.0;
    thick.ozone_absorption[2] = 0.0;
    return {{{"Earth-like", earth}, {"dusty", dusty}, {"thick", thick}}};
}

void surface_make(surface& s)
{
    constexpr float any = std::numeric_limits<float>::infinity();
    // colour; detail strength; heights and blend; detail layer; slopes and blend.
    s.materials = {{
        // Sand: under the sea, and on beaches.
        {{0.62f, 0.57f, 0.45f}, 0.35f, -any, 15.0f, 10.0f, sand_detail, 0.0f, 25.0f, 8.0f, 0.0f},
        // Grass on the lowlands, where it is not too steep.
        {{0.22f, 0.34f, 0.13f},
         0.45f,
         10.0f,
         1500.0f,
         400.0f,
         grass_detail,
         0.0f,
         28.0f,
         8.0f,
         0.0f},
        // Dry upland, brown and sparse.
        {{0.46f, 0.40f, 0.27f},
         0.45f,
         1200.0f,
         3000.0f,
         500.0f,
         grass_detail,
         0.0f,
         32.0f,
         8.0f,
         0.0f},
        // Bare rock on steep slopes, at every height.
        {{0.40f, 0.37f, 0.34f}, 0.6f, -any, any, 0.0f, rock_detail, 32.0f, 90.0f, 8.0f, 0.0f},
        // Scree and rock above the upland.
        {{0.52f, 0.50f, 0.48f}, 0.55f, 2800.0f, any, 400.0f, rock_detail, 0.0f, 90.0f, 0.0f, 0.0f},
        // Snow on the heights, where it is gentle enough to lie.
        {{0.93f, 0.94f, 0.96f}, 0.15f, 4500.0f, any, 400.0f, snow_detail, 0.0f, 38.0f, 7.0f, 0.0f},
        // Snow down to the upland, in hollows and on gentle slopes only.
        {{0.90f, 0.91f, 0.94f}, 0.15f, 3500.0f, any, 400.0f, snow_detail, 0.0f, 12.0f, 5.0f, 0.0f},
    }};

    s.details.resize(std::size_t{detail_size} * detail_size * detail_layers);
    for (std::uint32_t layer = 0; layer < detail_layers; ++layer)
    {
        for (std::uint32_t y = 0; y < detail_size; ++y)
        {
            for (std::uint32_t x = 0; x < detail_size; ++x)
            {
                const double u = (x + 0.5) / detail_size;
                const double v = (y + 0.5) / detail_size;
                const double d = 128.0 + 110.0 * detail_value(layer, u, v);
                s.details[(std::size_t{layer} * detail_size + y) * detail_size + x] =
                    static_cast<std::uint8_t>(std::clamp(d, 0.0, 255.0));
            }
        }
    }

    s.info = {};
    s.info.struct_size = sizeof(s.info);
    s.info.material_count = static_cast<std::uint32_t>(s.materials.size());
    s.info.materials = s.materials.data();
    s.info.material_size = sizeof(vgl_material);
    s.info.detail_size = detail_size;
    s.info.detail_count = detail_layers;
    s.info.details = s.details.data();
    s.info.detail_period = 3.0;
}

} // namespace planet
