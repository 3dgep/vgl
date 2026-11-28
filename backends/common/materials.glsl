// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeremiah van Oosten
//
// Surface materials (design document, section 7.7; vgl_material in vgl/render.h): the parts
// every backend's terrain shader shares, in the GLSL that HLSL also understands with the
// definitions atmosphere.glsl names. Each backend keeps the loop over the materials, which
// samples its own detail textures, and calls these.
//
// A material is three vec4s (backends/common/materials.hpp): its colour and detail strength;
// its heights and height blend, and its detail layer (negative for none); and its slopes and
// slope blend, in degrees.

// How much of a range a value is in: 1 between lo and hi, fading to 0 over blend beyond either,
// or at once for a blend of 0.
float vgl_range_weight(float x, float lo, float hi, float blend)
{
    float b = max(blend, 1e-3);
    return smoothstep(lo - b, lo, x) * (1.0 - smoothstep(hi, hi + b, x));
}

// How much a material applies at a height above mean sea level and a slope in degrees.
float vgl_material_weight(vec4 heights, vec4 slopes, float height, float slope)
{
    return vgl_range_weight(height, heights.x, heights.y, heights.z) *
           vgl_range_weight(slope, slopes.x, slopes.y, slopes.z);
}

// The slope in degrees of a surface with normal n, against the vertical up; both unit vectors in
// the same frame.
float vgl_slope_degrees(vec3 n, vec3 up)
{
    return degrees(acos(clamp(dot(n, up), -1.0, 1.0)));
}

// The weights of the three planar projections of a detail texture, along the x, y and z axes,
// for a unit normal in their frame: sharpened, so that each projection shows alone where the
// surface faces its axis, and blended only near the diagonals.
vec3 vgl_triplanar_weights(vec3 n)
{
    vec3 w = abs(n);
    w = w * w;
    w = w * w;
    return w / max(w.x + w.y + w.z, 1e-6);
}

// A colour shaded by detail: the near and far detail values, 0 to 1 with 0.5 neutral, lighten
// and darken it by up to strength. The near detail counts most; the far one, 8 times larger,
// breaks up the near one's repeats from farther away.
vec3 vgl_detail_shade(vec3 color, float near_detail, float far_detail, float strength)
{
    float d = 0.6 * (2.0 * near_detail - 1.0) + 0.4 * (2.0 * far_detail - 1.0);
    return color * max(1.0 + strength * d, 0.0);
}
