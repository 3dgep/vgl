// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeremiah van Oosten
//
// The procedural planet's terrain (design document, section 7.7): a sphere of 1,000 km radius
// whose heights are fractal noise, gradient noise summed over octaves from 2,000 km down to the
// spacing of each level's samples: continents, ridged mountain ranges where a coarse mask puts
// them, and hills elsewhere, from smooth plains to rough country, all bent by a coarse
// displacement so that coastlines and ranges do not look like blobs, evaluated in three dimensions
// on the sphere, in double precision, so that it has no seams at the date line, no pinching at the
// poles, and detail down to the ground. A tile at level L sums the octaves its samples resolve;
// with refine set, it builds on the parent's heights, which the library passes in each request: it
// takes the parent's finest octaves out of them, as interpolated, and adds them back exact with its
// own.

#ifndef VGL_SAMPLES_PLANET_TERRAIN_HPP
#define VGL_SAMPLES_PLANET_TERRAIN_HPP

#include <vgl/context.hpp>

#include <atomic>
#include <cstdint>

namespace planet
{

// The planet: a sphere, and its deepest level, at which samples are about 19 cm apart.
inline constexpr double radius = 1.0e6;
inline constexpr std::uint32_t max_level = 17;
inline constexpr std::uint32_t tile_size = 129;

// The heights the terrain can have: the octaves' amplitudes add up to less than this.
inline constexpr double height_bound = 12000.0;

// Gradient noise at a point, about -1 to 1, varying over a unit of distance; octave picks one
// of many independent fields.
[[nodiscard]] double noise(double x, double y, double z, std::uint32_t octave) noexcept;

// The number of octaves a tile at a level sums: those whose wavelength spans at least two of
// its samples.
[[nodiscard]] std::uint32_t octaves_at(std::uint32_t level) noexcept;

// The sum of octaves first to first + count - 1 at a point in ECEF metres, on the sphere.
[[nodiscard]] double
height(double x, double y, double z, std::uint32_t first, std::uint32_t count) noexcept;

// The terrain at a point of the sphere, with the octaves of a level.
[[nodiscard]] double height_at_level(double x, double y, double z, std::uint32_t level) noexcept;

// The generator: fills a tile's heights, counting its work.
class terrain_generator final : public vgl::generator
{
public:
    explicit terrain_generator(bool refine) : refine_(refine) {}

    vgl::result generate(const vgl_generator_request& request,
                         float* out_heights) noexcept override;

    // Tiles generated, the deepest level among them, and the time spent, in seconds.
    [[nodiscard]] std::uint64_t tiles() const noexcept { return tiles_.load(); }
    [[nodiscard]] std::uint32_t deepest() const noexcept { return deepest_.load(); }
    [[nodiscard]] double seconds() const noexcept
    {
        return 1e-9 * static_cast<double>(nanoseconds_.load());
    }
    [[nodiscard]] bool refines() const noexcept { return refine_; }

private:
    bool refine_ = false;
    std::atomic<std::uint64_t> tiles_{0};
    std::atomic<std::uint32_t> deepest_{0};
    std::atomic<std::uint64_t> nanoseconds_{0};
};

} // namespace planet

#endif // VGL_SAMPLES_PLANET_TERRAIN_HPP
