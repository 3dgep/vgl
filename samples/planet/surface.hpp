// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeremiah van Oosten
//
// The procedural planet's surface materials (design document, section 7.7; vgl_material in
// vgl/render.h): sand, grass, upland, rock, scree and snow, by height and slope, each shaded up
// close by a detail texture that the sample makes: tileable noise, of rock, grass, sand and
// snow.

#ifndef VGL_SAMPLES_PLANET_SURFACE_HPP
#define VGL_SAMPLES_PLANET_SURFACE_HPP

#include <vgl/render.h>

#include <array>
#include <cstdint>
#include <vector>

namespace planet
{

// The materials and their detail textures, which info points into.
struct surface
{
    std::array<vgl_material, 7> materials{};
    std::vector<std::uint8_t> details;
    vgl_materials_info info{};
};

// Makes the surface. It must stay where it is while info is used.
void surface_make(surface& s);

} // namespace planet

#endif // VGL_SAMPLES_PLANET_SURFACE_HPP
