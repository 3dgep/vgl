// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeremiah van Oosten

#include "terrain.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <new>
#include <numbers>
#include <vector>

namespace planet
{

namespace
{

// Octave i has a wavelength of first_wavelength / 2^i. The first three shape the continents,
// halving in amplitude; the rest are hills and mountains.
constexpr double first_wavelength = 2.0e6;
constexpr std::uint32_t continent_octaves = 3;
constexpr double continent_amplitude = 1500.0;
// Raises the continents a little, for more land than sea.
constexpr double land_bias = 250.0;
// Hills: each octave takes hill_gain times the amplitude of the one before, more than half, so
// that the ground grows rougher at smaller scales, as real terrain does: slopes of a few degrees
// at a metre, which the light shows when walking. How rough varies from smooth plains to rough
// hill country.
constexpr double hill_amplitude = 2500.0; // Of octave 0; octave i has hill_gain^i of it.
constexpr double hill_gain = 0.6;
// Mountains: ridged noise, sharp crests between valleys, from ranges 250 km across down to
// ridges 2 km across, octave ridge_knee; finer ridges halve in amplitude, so that their slopes
// stop growing and the hills' roughness takes over, rather than spires a metre high and wide.
constexpr double ridge_amplitude = 1800.0; // Of the first ridged octave, the continents' last + 1.
constexpr double ridge_gain = 0.65;
constexpr std::uint32_t ridge_knee = 10;
// The whole terrain is looked up at a displaced point, which bends coastlines and ranges.
constexpr double warp_wavelength = 5.0e5;
constexpr double warp_distance = 6.0e4;
// The wavelengths of the masks: where the mountains are, and how rough the hills are.
constexpr double mountain_wavelength = 7.0e5;
constexpr double roughness_wavelength = 2.5e5;

std::uint64_t mix(std::uint64_t x) noexcept
{
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdull;
    x ^= x >> 33;
    x *= 0xc4ceb9fe1a85ec53ull;
    x ^= x >> 33;
    return x;
}

// The dot product of a lattice corner's gradient, one of the twelve edges of a cube, with the
// offset from it.
double corner(std::int64_t ix,
              std::int64_t iy,
              std::int64_t iz,
              std::uint32_t octave,
              double dx,
              double dy,
              double dz) noexcept
{
    const std::uint64_t h = mix(static_cast<std::uint64_t>(ix) * 0x9e3779b97f4a7c15ull ^
                                static_cast<std::uint64_t>(iy) * 0xbf58476d1ce4e5b9ull ^
                                static_cast<std::uint64_t>(iz) * 0x94d049bb133111ebull ^
                                (octave + 1ull) * 0x2545f4914f6cdd1dull);
    switch (h % 12u)
    {
    case 0:
        return dx + dy;
    case 1:
        return -dx + dy;
    case 2:
        return dx - dy;
    case 3:
        return -dx - dy;
    case 4:
        return dx + dz;
    case 5:
        return -dx + dz;
    case 6:
        return dx - dz;
    case 7:
        return -dx - dz;
    case 8:
        return dy + dz;
    case 9:
        return -dy + dz;
    case 10:
        return dy - dz;
    default:
        return -dy - dz;
    }
}

double fade(double t) noexcept
{
    return t * t * t * (t * (t * 6.0 - 15.0) + 10.0);
}

double lerp(double a, double b, double t) noexcept
{
    return a + (b - a) * t;
}

} // namespace

double noise(double x, double y, double z, std::uint32_t octave) noexcept
{
    const double fx = std::floor(x);
    const double fy = std::floor(y);
    const double fz = std::floor(z);
    const auto ix = static_cast<std::int64_t>(fx);
    const auto iy = static_cast<std::int64_t>(fy);
    const auto iz = static_cast<std::int64_t>(fz);
    const double dx = x - fx;
    const double dy = y - fy;
    const double dz = z - fz;
    const double u = fade(dx);
    const double v = fade(dy);
    const double w = fade(dz);
    const double c000 = corner(ix, iy, iz, octave, dx, dy, dz);
    const double c100 = corner(ix + 1, iy, iz, octave, dx - 1.0, dy, dz);
    const double c010 = corner(ix, iy + 1, iz, octave, dx, dy - 1.0, dz);
    const double c110 = corner(ix + 1, iy + 1, iz, octave, dx - 1.0, dy - 1.0, dz);
    const double c001 = corner(ix, iy, iz + 1, octave, dx, dy, dz - 1.0);
    const double c101 = corner(ix + 1, iy, iz + 1, octave, dx - 1.0, dy, dz - 1.0);
    const double c011 = corner(ix, iy + 1, iz + 1, octave, dx, dy - 1.0, dz - 1.0);
    const double c111 = corner(ix + 1, iy + 1, iz + 1, octave, dx - 1.0, dy - 1.0, dz - 1.0);
    return lerp(lerp(lerp(c000, c100, u), lerp(c010, c110, u), v),
                lerp(lerp(c001, c101, u), lerp(c011, c111, u), v),
                w);
}

std::uint32_t octaves_at(std::uint32_t level) noexcept
{
    // The samples' spacing along the equator, where it is widest.
    const double spacing =
        radius * std::numbers::pi / std::ldexp(1.0, static_cast<int>(level)) / (tile_size - 1);
    const double count = std::floor(std::log2(first_wavelength / (2.0 * spacing))) + 1.0;
    return static_cast<std::uint32_t>(std::clamp(count, 1.0, 40.0));
}

namespace
{

double smoothstep(double edge0, double edge1, double x) noexcept
{
    const double t = std::clamp((x - edge0) / (edge1 - edge0), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

// What every octave of a point depends on, from a few octaves of coarse noise at every level,
// so that each octave stays a term of its own, which refining adds alone: the displaced point,
// the continents' height, and the masks of mountains and of the hills' roughness.
struct fields
{
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double continent = 0.0;
    double mountains = 0.0; // 0 to 1.
    double roughness = 0.0; // 0.25 to 1.
};

// Octave numbers of the masks' noise, apart from the terrain's.
constexpr std::uint32_t warp_field = 100;
constexpr std::uint32_t mountain_field = 103;
constexpr std::uint32_t roughness_field = 104;
constexpr std::uint32_t ridge_field = 50; // Added to an octave's number for its ridges.

fields fields_at(double x, double y, double z) noexcept
{
    fields f;
    const double w = 1.0 / warp_wavelength;
    f.x = x + warp_distance * noise(x * w, y * w, z * w, warp_field);
    f.y = y + warp_distance * noise(x * w, y * w, z * w, warp_field + 1);
    f.z = z + warp_distance * noise(x * w, y * w, z * w, warp_field + 2);
    for (std::uint32_t i = 0; i < continent_octaves; ++i)
    {
        const double frequency = std::ldexp(1.0 / first_wavelength, static_cast<int>(i));
        f.continent += std::ldexp(continent_amplitude, -static_cast<int>(i)) *
                       noise(f.x * frequency, f.y * frequency, f.z * frequency, i);
    }
    f.continent += land_bias;
    const double m = 1.0 / mountain_wavelength;
    // Ranges on land, rising from its coasts.
    f.mountains = smoothstep(0.05, 0.45, noise(f.x * m, f.y * m, f.z * m, mountain_field)) *
                  smoothstep(-200.0, 800.0, f.continent);
    const double r = 1.0 / roughness_wavelength;
    f.roughness =
        0.25 + 0.75 * smoothstep(-0.35, 0.45, noise(f.x * r, f.y * r, f.z * r, roughness_field));
    return f;
}

// The sum of octaves first to end - 1 at a point's fields.
double octaves_of(const fields& f, std::uint32_t first, std::uint32_t end) noexcept
{
    double sum = first == 0 ? f.continent : 0.0;
    for (std::uint32_t i = std::max(first, continent_octaves); i < end; ++i)
    {
        const double frequency = std::ldexp(1.0 / first_wavelength, static_cast<int>(i));
        const double fx = f.x * frequency;
        const double fy = f.y * frequency;
        const double fz = f.z * frequency;
        const double hill =
            hill_amplitude * std::pow(hill_gain, static_cast<double>(i)) * noise(fx, fy, fz, i);
        sum += ((1.0 - f.mountains) * f.roughness + 0.4 * f.mountains) * hill;
        if (f.mountains > 0.0) // Most of the planet has none, and skips their noise.
        {
            // A crest where the noise crosses zero, squared to sharpen it, about zero on average.
            const double crest = 1.0 - std::fabs(noise(fx, fy, fz, i + ridge_field));
            const std::uint32_t steep = std::min(i, ridge_knee);
            const double ridge =
                ridge_amplitude *
                std::pow(ridge_gain, static_cast<double>(steep - continent_octaves)) *
                std::ldexp(1.0, -static_cast<int>(i - steep)) * 2.0 * (crest * crest - 0.5);
            sum += f.mountains * ridge;
        }
    }
    return sum;
}

// Refining keeps this many of the parent's finest octaves out of its interpolated heights.
constexpr std::uint32_t refine_lag = 3;

} // namespace

double height(double x, double y, double z, std::uint32_t first, std::uint32_t count) noexcept
{
    return octaves_of(fields_at(x, y, z), first, first + count);
}

double height_at_level(double x, double y, double z, std::uint32_t level) noexcept
{
    return height(x, y, z, 0, octaves_at(level));
}

vgl::result terrain_generator::generate(const vgl_generator_request& r, float* out) noexcept
{
    const auto start = std::chrono::steady_clock::now();
    const std::size_t count = static_cast<std::size_t>(r.samples_per_side) * r.samples_per_side;
    const std::uint32_t octaves = octaves_at(r.level);
    const bool refine = refine_ && r.parent_heights != nullptr && r.border == 0;
    if (!refine)
    {
        for (std::size_t k = 0; k < count; ++k)
        {
            const vgl_dvec3& p = r.positions[k];
            out[k] = static_cast<float>(height_at_level(p.x, p.y, p.z, r.level));
        }
    }
    else
    {
        // The parent's heights hold its octaves, interpolated between its samples, which are
        // the tile's even samples. Interpolation smooths its finest octaves most, so those are
        // taken out as the parent has them, interpolated the same way from the even samples,
        // and evaluated again at every sample: h = parent - lerp(lagged) + lagged + new. The
        // interpolation's error is then that of coarser, smoother octaves.
        const std::uint32_t mid = octaves_at(r.level - 1);
        const std::uint32_t low = std::max(mid - std::min(refine_lag, mid), continent_octaves);
        const std::uint32_t n = r.samples_per_side;
        std::vector<double> lagged;
        try
        {
            lagged.resize(count);
        }
        catch (const std::bad_alloc&)
        {
            return vgl::result::out_of_memory; // Generated again when next needed.
        }
        for (std::size_t k = 0; k < count; ++k)
        {
            const vgl_dvec3& p = r.positions[k];
            const fields f = fields_at(p.x, p.y, p.z);
            lagged[k] = octaves_of(f, low, mid);
            out[k] = static_cast<float>(octaves_of(f, mid, octaves));
        }
        // The tile's half of the parent starts on a parent sample, so even samples are the
        // parent's, and odd ones lie half way between two or four of them.
        for (std::uint32_t j = 0; j < n; ++j)
        {
            const std::uint32_t j0 = j - (j & 1u);
            const std::uint32_t j1 = j + (j & 1u);
            for (std::uint32_t i = 0; i < n; ++i)
            {
                const std::uint32_t i0 = i - (i & 1u);
                const std::uint32_t i1 = i + (i & 1u);
                const double interpolated = 0.25 * (lagged[static_cast<std::size_t>(j0) * n + i0] +
                                                    lagged[static_cast<std::size_t>(j0) * n + i1] +
                                                    lagged[static_cast<std::size_t>(j1) * n + i0] +
                                                    lagged[static_cast<std::size_t>(j1) * n + i1]);
                const std::size_t k = static_cast<std::size_t>(j) * n + i;
                out[k] = static_cast<float>(static_cast<double>(r.parent_heights[k]) -
                                            interpolated + lagged[k] + out[k]);
            }
        }
    }
    const auto spent = std::chrono::steady_clock::now() - start;
    tiles_.fetch_add(1);
    nanoseconds_.fetch_add(static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(spent).count()));
    std::uint32_t deepest = deepest_.load();
    while (r.level > deepest && !deepest_.compare_exchange_weak(deepest, r.level))
    {
    }
    return vgl::result::success;
}

} // namespace planet
