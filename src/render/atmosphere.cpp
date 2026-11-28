// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeremiah van Oosten
//
// The Earth's atmosphere, the backends' default (vgl_atmosphere in vgl/render.h).

#include <vgl/render.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

extern "C" VGL_API vgl_result vgl_atmosphere_earth_get(vgl_atmosphere* out_atmosphere)
{
    if (out_atmosphere == nullptr || out_atmosphere->struct_size < 8)
    {
        return VGL_RESULT_INVALID_ARGUMENT;
    }
    // Bruneton's and Hillaire's values for the Earth, per metre.
    vgl_atmosphere a{};
    a.height = 100000.0;
    a.rayleigh_scattering[0] = 5.802e-6;
    a.rayleigh_scattering[1] = 13.558e-6;
    a.rayleigh_scattering[2] = 33.1e-6;
    a.rayleigh_scale_height = 8000.0;
    a.mie_scattering = 3.996e-6;
    a.mie_extinction = 4.44e-6;
    a.mie_scale_height = 1200.0;
    a.mie_asymmetry = 0.8;
    a.ozone_absorption[0] = 0.65e-6;
    a.ozone_absorption[1] = 1.881e-6;
    a.ozone_absorption[2] = 0.085e-6;
    a.ozone_centre = 25000.0;
    a.ozone_width = 15000.0;
    a.sun_color[0] = 1.0;
    a.sun_color[1] = 1.0;
    a.sun_color[2] = 1.0;
    // The fields that fit in the caller's structure (docs/c-api.md, section 8.4).
    const auto size =
        static_cast<std::uint32_t>(std::min<std::size_t>(out_atmosphere->struct_size, sizeof(a)));
    a.struct_size = size;
    std::memcpy(out_atmosphere, &a, size);
    return VGL_RESULT_SUCCESS;
}
