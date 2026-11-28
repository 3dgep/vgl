// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeremiah van Oosten
//
// Tests of a planet's atmosphere: the Earth's (vgl_atmosphere_earth_get), and the CPU side that
// the backends share (backends/common/atmosphere_params.hpp): checking a host's, and packing it
// for the shaders with its zenith transmittance.

#include "backends/common/atmosphere_params.hpp"
#include "vgl_test.hpp"

#include <cmath>
#include <cstdint>
#include <limits>

using namespace vgl::backends;

namespace
{

vgl_atmosphere earth()
{
    vgl_atmosphere a{};
    a.struct_size = sizeof(a);
    CHECK_EQ(vgl_atmosphere_earth_get(&a), VGL_RESULT_SUCCESS);
    return a;
}

} // namespace

TEST_CASE(the_earths_atmosphere_is_written_as_far_as_it_fits)
{
    const vgl_atmosphere a = earth();
    CHECK_EQ(a.struct_size, static_cast<std::uint32_t>(sizeof(vgl_atmosphere)));
    CHECK_EQ(a.height, 100000.0);
    CHECK_EQ(a.rayleigh_scattering[2], 33.1e-6);
    CHECK_EQ(a.mie_asymmetry, 0.8);
    CHECK_EQ(a.sun_color[0], 1.0);
    CHECK(atmosphere_check(a) == nullptr);

    // An older, shorter structure gets the fields that fit, and the rest stay.
    vgl_atmosphere shorter{};
    shorter.struct_size = 16;
    shorter.rayleigh_scale_height = 7.0;
    CHECK_EQ(vgl_atmosphere_earth_get(&shorter), VGL_RESULT_SUCCESS);
    CHECK_EQ(shorter.struct_size, 16u);
    CHECK_EQ(shorter.height, 100000.0);
    CHECK_EQ(shorter.rayleigh_scale_height, 7.0);
    shorter.struct_size = 4;
    CHECK_EQ(vgl_atmosphere_earth_get(&shorter), VGL_RESULT_INVALID_ARGUMENT);
    CHECK_EQ(vgl_atmosphere_earth_get(nullptr), VGL_RESULT_INVALID_ARGUMENT);
}

TEST_CASE(atmospheres_are_checked)
{
    const vgl_atmosphere valid = earth();
    vgl_atmosphere a = valid;
    a.height = 0.0;
    CHECK(atmosphere_check(a) != nullptr);
    a = valid;
    a.rayleigh_scattering[1] = -1e-6;
    CHECK(atmosphere_check(a) != nullptr);
    a = valid;
    a.mie_scale_height = std::numeric_limits<double>::infinity();
    CHECK(atmosphere_check(a) != nullptr);
    a = valid;
    a.mie_extinction = a.mie_scattering / 2.0; // Less than it scatters.
    CHECK(atmosphere_check(a) != nullptr);
    a = valid;
    a.mie_asymmetry = 1.0;
    CHECK(atmosphere_check(a) != nullptr);
    a = valid;
    a.sun_color[2] = std::numeric_limits<double>::quiet_NaN();
    CHECK(atmosphere_check(a) != nullptr);
    a = valid;
    a.ozone_width = 0.0;
    CHECK(atmosphere_check(a) != nullptr);
    // Without ozone or haze, an atmosphere is still valid.
    a = valid;
    a.ozone_absorption[0] = a.ozone_absorption[1] = a.ozone_absorption[2] = 0.0;
    a.mie_scattering = a.mie_extinction = 0.0;
    CHECK(atmosphere_check(a) == nullptr);
}

TEST_CASE(atmospheres_are_packed_in_kilometres)
{
    const atmosphere_params p = atmosphere_pack(earth());
    CHECK_NEAR(p[0], 5.802e-3, 1e-9); // The air's scattering, per kilometre.
    CHECK_NEAR(p[3], 8.0, 1e-6);      // Its scale height.
    CHECK_NEAR(p[7], 3.996e-3, 1e-9); // The haze's scattering.
    CHECK_NEAR(p[10], 0.8, 1e-6);     // Its asymmetry.
    CHECK_NEAR(p[11], 100.0, 1e-6);   // The atmosphere's height.
    CHECK_NEAR(p[12], 25.0, 1e-6);    // The ozone layer's centre.
    CHECK_EQ(p[20], 1.0f);            // The sun's colour.
    // The zenith transmittance: exp(-(Rayleigh 8 km + Mie 1.2 km + ozone 15 km)), the values
    // the shaders had as constants for the Earth, within the top's cut-off.
    CHECK_NEAR(p[16], 0.940, 0.001);
    CHECK_NEAR(p[17], 0.868, 0.001);
    CHECK_NEAR(p[18], 0.762, 0.001);

    // A thicker atmosphere lets less light through.
    vgl_atmosphere thick = earth();
    thick.rayleigh_scattering[2] *= 4.0;
    const atmosphere_params q = atmosphere_pack(thick);
    CHECK(q[18] < p[18] * 0.5f);
    CHECK_NEAR(q[16], p[16], 1e-6);
}
