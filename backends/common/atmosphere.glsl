// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeremiah van Oosten
//
// The atmosphere that every backend draws (design document, section 7.6): single scattering by
// air (Rayleigh) and haze (Mie), and absorption by ozone, integrated along the view ray, with
// the sunlight's own path through the atmosphere to each point along it. It is written in the
// part of GLSL that HLSL shares once vec2, vec3, vec4 and mix are defined as float2, float3,
// float4 and lerp, VGL_CONST as static const and VGL_STATIC as static: the OpenGL backend includes it as it is, the
// Direct3D 11 backend's HLSL and the Ogre backend's unified shaders with those definitions.
//
// Distances are in kilometres, in a frame along the ECEF axes in which the ellipsoid is a sphere
// of its semi-major axis: the z axis is stretched by a / b. Heights in that frame differ from
// those above the ellipsoid by at most a third of a percent, which the atmosphere cannot show.

#ifndef VGL_CONST
#define VGL_CONST const
#endif
// A global the shader writes: static in HLSL.
#ifndef VGL_STATIC
#define VGL_STATIC
#endif
// GLSL's two-argument atan, which HLSL calls atan2.
#ifndef VGL_ATAN2
#define VGL_ATAN2(y, x) atan(y, x)
#endif

// The atmosphere (vgl_atmosphere in vgl/render.h), which each shader sets first with
// vgl_atmosphere_set and then vgl_planet_set: scattering and absorption per kilometre at the
// ground, and the heights over which they fall off; the atmosphere's height; the transmittance
// of the sunlight with the sun overhead at the ground; and the sun's colour. The Earth's, as
// in Bruneton's and Hillaire's models, unless the host gives another
// (backends/common/atmosphere_params.hpp packs them).
VGL_STATIC vec3 vgl_rayleigh_scattering;
VGL_STATIC float vgl_rayleigh_height;
VGL_STATIC float vgl_mie_scattering;
VGL_STATIC float vgl_mie_extinction;
VGL_STATIC float vgl_mie_height;
VGL_STATIC float vgl_mie_g;
VGL_STATIC vec3 vgl_ozone_absorption;
VGL_STATIC float vgl_ozone_centre; // Its layer is a tent around this height,
VGL_STATIC float vgl_ozone_width;  // falling to nothing this far above and below.
VGL_STATIC float vgl_atmosphere_height;
// The sunlight's transmittance with the sun overhead at the ground, by which the terrain's
// lighting divides it, so that the midday sun lights the terrain as it does without the
// atmosphere.
VGL_STATIC vec3 vgl_zenith_transmittance;
VGL_STATIC vec3 vgl_sun_color;

// The planet's radius and the atmosphere's top, in kilometres, which vgl_planet_set sets.
VGL_STATIC float vgl_ground_radius;
VGL_STATIC float vgl_top_radius;

// Sets the atmosphere from its six vec4s (atmosphere_params.hpp).
void vgl_atmosphere_set(vec4 p0, vec4 p1, vec4 p2, vec4 p3, vec4 p4, vec4 p5)
{
    vgl_rayleigh_scattering = p0.xyz;
    vgl_rayleigh_height = p0.w;
    vgl_ozone_absorption = p1.xyz;
    vgl_mie_scattering = p1.w;
    vgl_mie_extinction = p2.x;
    vgl_mie_height = p2.y;
    vgl_mie_g = p2.z;
    vgl_atmosphere_height = p2.w;
    vgl_ozone_centre = p3.x;
    vgl_ozone_width = p3.y;
    vgl_zenith_transmittance = p4.xyz;
    vgl_sun_color = p5.xyz;
}

// Sets the planet from the camera's place in the atmosphere's frame and its height above the
// ground, whose difference is the planet's radius, the context's semi-major axis
// (atmosphere_view.hpp): in float, to within a few metres, which the atmosphere cannot show.
// After vgl_atmosphere_set, whose height it takes.
void vgl_planet_set(vec3 camera_km, float camera_height)
{
    vgl_ground_radius = length(camera_km) - camera_height;
    vgl_top_radius = vgl_ground_radius + vgl_atmosphere_height;
}

VGL_CONST float vgl_pi = 3.14159265;

// The densities of air, haze and ozone at a height, relative to their peaks.
vec3 vgl_densities(float height)
{
    float h = max(height, 0.0);
    return vec3(exp(-h / vgl_rayleigh_height),
                exp(-h / vgl_mie_height),
                max(1.0 - abs(h - vgl_ozone_centre) / vgl_ozone_width, 0.0));
}

vec3 vgl_extinction(vec3 d)
{
    return vgl_rayleigh_scattering * d.x + vec3(vgl_mie_extinction, vgl_mie_extinction, vgl_mie_extinction) * d.y +
           vgl_ozone_absorption * d.z;
}

// Where a ray from radius r, at cosine mu from the vertical, meets the sphere of radius s:
// below 0 if it does not. dr is s - r, given apart so that it keeps its precision near the
// sphere. The discriminant (s - r)(s + r) + r^2 mu^2 avoids the difference of squares of radii.
float vgl_sphere_discriminant(float r, float mu, float s, float dr)
{
    return dr * (s + r) + r * r * mu * mu;
}

// The radius at a distance t along a ray from radius r at cosine mu.
float vgl_radius_at(float r, float mu, float t)
{
    return sqrt(max(r * r + t * (t + 2.0 * r * mu), 0.0));
}

// The sunlight that reaches a point at radius r, with the sun at cosine mu_s from its vertical,
// for sunlight of the sun's colour above the atmosphere: none when the ground is in the way.
vec3 vgl_sun_transmittance(float r, float mu_s)
{
    float dr_ground = vgl_ground_radius - r;
    if (mu_s < 0.0 && vgl_sphere_discriminant(r, mu_s, vgl_ground_radius, dr_ground) >= 0.0)
    {
        return vec3(0.0, 0.0, 0.0);
    }
    float disc = vgl_sphere_discriminant(r, mu_s, vgl_top_radius, vgl_top_radius - r);
    float length_to_top = max(-r * mu_s + sqrt(max(disc, 0.0)), 0.0);
    float dt = length_to_top / 6.0;
    vec3 optical = vec3(0.0, 0.0, 0.0);
    for (int i = 0; i < 6; ++i)
    {
        float ri = vgl_radius_at(r, mu_s, (float(i) + 0.5) * dt);
        optical += vgl_extinction(vgl_densities(ri - vgl_ground_radius)) * dt;
    }
    return vgl_sun_color * exp(-optical);
}

float vgl_rayleigh_phase(float nu)
{
    return 3.0 / (16.0 * vgl_pi) * (1.0 + nu * nu);
}

// Cornette and Shanks' phase function.
float vgl_mie_phase(float nu)
{
    float g2 = vgl_mie_g * vgl_mie_g;
    float k = 3.0 / (8.0 * vgl_pi) * (1.0 - g2) / (2.0 + g2);
    return k * (1.0 + nu * nu) / pow(max(1.0 + g2 - 2.0 * vgl_mie_g * nu, 1e-4), 1.5);
}

// The light scattered towards the eye along a ray, for sunlight of irradiance 1, and the
// transmittance along it. The ray starts at origin, height above the ground, and runs along the
// unit direction for up to max_distance, or until it leaves the atmosphere or meets the ground.
// sun is the unit direction towards the sun. steps samples it.
void vgl_atmosphere(vec3 origin,
                    float height,
                    vec3 direction,
                    float max_distance,
                    vec3 sun,
                    int steps,
                    out vec3 inscatter,
                    out vec3 transmittance)
{
    inscatter = vec3(0.0, 0.0, 0.0);
    transmittance = vec3(1.0, 1.0, 1.0);
    float r = vgl_ground_radius + height;
    float mu = dot(origin, direction) / r;
    float dr_top = vgl_atmosphere_height - height;
    float disc_top = vgl_sphere_discriminant(r, mu, vgl_top_radius, dr_top);
    if (disc_top < 0.0)
    {
        return; // The ray passes the atmosphere by.
    }
    float root_top = sqrt(disc_top);
    float t_far = -r * mu + root_top;
    // From space, the ray enters the atmosphere further on.
    float t_near = dr_top < 0.0 ? -r * mu - root_top : 0.0;
    if (t_far <= 0.0)
    {
        return;
    }
    t_near = max(t_near, 0.0);
    float disc_ground = vgl_sphere_discriminant(r, mu, vgl_ground_radius, -height);
    if (mu < 0.0 && disc_ground >= 0.0)
    {
        t_far = min(t_far, max(-r * mu - sqrt(disc_ground), 0.0));
    }
    t_far = min(t_far, max_distance);
    if (t_far <= t_near)
    {
        return;
    }
    float nu = dot(direction, sun);
    float phase_r = vgl_rayleigh_phase(nu);
    float phase_m = vgl_mie_phase(nu);
    float dt = (t_far - t_near) / float(steps);
    vec3 optical = vec3(0.0, 0.0, 0.0);
    for (int i = 0; i < steps; ++i)
    {
        float t = t_near + (float(i) + 0.5) * dt;
        vec3 p = origin + direction * t;
        float ri = vgl_radius_at(r, mu, t);
        vec3 d = vgl_densities(ri - vgl_ground_radius);
        vec3 ext = vgl_extinction(d) * dt;
        vec3 to_here = exp(-(optical + 0.5 * ext));
        vec3 sunlight = vgl_sun_transmittance(ri, dot(p, sun) / ri);
        vec3 scattering = vgl_rayleigh_scattering * (d.x * phase_r) +
                          vec3(vgl_mie_scattering, vgl_mie_scattering, vgl_mie_scattering) * (d.y * phase_m);
        inscatter += to_here * sunlight * scattering * dt;
        optical += ext;
    }
    transmittance = exp(-optical);
}

// How bright the scattered light shows, for sunlight of irradiance 1.
VGL_CONST float vgl_sky_brightness = 12.0;

// How much of the terrain's ambient light remains with the sun at cosine mu_s from its vertical:
// all of it by day, fading through twilight to a little at night.
float vgl_daylight(float mu_s)
{
    return mix(0.08, 1.0, smoothstep(-0.15, 0.2, mu_s));
}

// From linear light to the display: an exponential curve that keeps dim colours as they are
// and rolls bright ones off towards white.
vec3 vgl_expose(vec3 c)
{
    return vec3(1.0, 1.0, 1.0) - exp(-c);
}

// How much of a star shows through the sky in a direction from the camera: all of it where the
// sky is dark, fading to none where it is a little brighter than a faint star, as by day. The
// sky pass then dims what shows by the transmittance.
float vgl_star_visibility(vec3 origin, float height, vec3 direction, vec3 sun)
{
    vec3 inscatter;
    vec3 transmittance;
    vgl_atmosphere(origin, height, direction, 1.0e9, sun, 8, inscatter, transmittance);
    vec3 sky = vgl_expose(inscatter * vgl_sky_brightness);
    return clamp(1.0 - 8.0 * dot(sky, vec3(0.2126, 0.7152, 0.0722)), 0.0, 1.0);
}

// The clouds: a shell at a height above the ground, whose coverage the host gives as an image of
// the whole globe in latitude and longitude (design document, section 7.6). These functions
// find where a ray meets it, where on the image that is, and how the clouds there look; the
// backends sample the image themselves, since each declares its textures its own way.

// Where a ray from origin, height above the ground, along the unit direction first meets the
// cloud shell at cloud_height, within max_distance: the distance, or below 0 if it does not.
float vgl_cloud_distance(vec3 origin, float height, vec3 direction, float cloud_height, float max_distance)
{
    float r = vgl_ground_radius + height;
    float mu = dot(origin, direction) / r;
    float shell = vgl_ground_radius + cloud_height;
    float disc = vgl_sphere_discriminant(r, mu, shell, cloud_height - height);
    if (disc < 0.0)
    {
        return -1.0;
    }
    float root = sqrt(disc);
    // From below the shell, the far root; from above, the near one.
    float t = height < cloud_height ? -r * mu + root : -r * mu - root;
    // A ray from above that meets the ground first passes no clouds, which lie above it.
    float disc_ground = vgl_sphere_discriminant(r, mu, vgl_ground_radius, -height);
    if (height >= cloud_height && mu < 0.0 && disc_ground >= 0.0 && -r * mu - sqrt(disc_ground) < t)
    {
        return -1.0;
    }
    return t > 0.0 && t < max_distance ? t : -1.0;
}

// The cloud image's coordinates at a point of the atmosphere's frame: u east from 180 W, v
// south from 90 N. The latitude is the geodetic one of the ellipsoid's point under it.
vec2 vgl_cloud_uv(vec3 p)
{
    float lon = VGL_ATAN2(p.y, p.x);
    // The frame stretches z by a / b; the geodetic latitude is atan(a / b * z / r_xy) there.
    float lat = VGL_ATAN2(p.z * 1.0033640898, length(p.xy));
    return vec2(lon / (2.0 * vgl_pi) + 0.5, 0.5 - lat / vgl_pi);
}

// The level of the cloud image's mip chain for a footprint on the shell, in kilometres, with
// texels texel_km wide at the equator.
float vgl_cloud_lod(float footprint_km, float texel_km)
{
    return max(log2(max(footprint_km, 1e-6) / texel_km), 0.0);
}

// How opaque the clouds are, from the image's coverage: clear where the image is dark, as over
// the sea, and opaque where it is white.
float vgl_cloud_alpha(float coverage)
{
    return smoothstep(0.12, 0.8, coverage);
}

// How much of the clouds shows from a camera at height, for the shell at cloud_height and the
// image's texels texel_km wide: all of them from afar, fading out as the camera comes down to
// the shell, from twenty texels above it to one, before the thin shell fills the view with its
// blurred texels, and back within a kilometre below it, so that they do not pop in when the
// camera goes through.
float vgl_cloud_fade(float height, float cloud_height, float texel_km)
{
    float above = height - cloud_height;
    float texel = max(texel_km, 1.0);
    return above >= 0.0 ? smoothstep(texel, 20.0 * texel, above) : smoothstep(0.0, 1.0, -above);
}

// The clouds' colour at a point of the shell, lit by the sunlight that reaches it and the
// daylight around, and darker seen from below, the thicker they are.
vec3 vgl_cloud_light(vec3 p, vec3 sun, float alpha, bool from_below)
{
    float r = length(p);
    float mu_s = dot(p, sun) / r;
    vec3 sunlight = vgl_sun_transmittance(r, mu_s) / vgl_zenith_transmittance;
    float lit = smoothstep(-0.05, 0.15, mu_s);
    vec3 c = vec3(0.92, 0.93, 0.95) * (0.25 * vgl_daylight(mu_s) + 0.75 * lit * sunlight);
    if (from_below)
    {
        c *= mix(1.0, 0.45, alpha);
    }
    return c;
}

// Where the sunlight to a point below the cloud shell crosses it: the distance from the point
// towards the sun, or below 0 for a point above the shell.
float vgl_cloud_shadow_distance(vec3 p, vec3 sun, float cloud_height)
{
    float r = length(p);
    float h = r - vgl_ground_radius;
    if (h >= cloud_height)
    {
        return -1.0;
    }
    float mu_s = dot(p, sun) / r;
    float shell = vgl_ground_radius + cloud_height;
    float disc = vgl_sphere_discriminant(r, mu_s, shell, cloud_height - h);
    return -r * mu_s + sqrt(max(disc, 0.0));
}
