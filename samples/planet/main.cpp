// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeremiah van Oosten
//
// Procedural planet sample (design document, section 7.7): a planet of 1,000 km radius whose
// terrain a generator fills as the camera moves (terrain.hpp), drawn by the OpenGL backend in a
// GLFW window, from orbit down to walking on the ground, where its samples are about 19 cm
// apart. It reads no data: there are no packs, and the terrain is coloured by height, with a sea
// at the ellipsoid and the Earth's atmosphere over it.
//
//   vgl-planet [--refine] [--check] [--save <directory>]
//
// Controls: as in the OpenGL sample (samples/common/navigation.hpp), to fly around the planet;
// G lands on the ground at the centre of the view and walks there, or takes off again. Walking,
// W, A, S and D or the arrows walk, with shift to run, and dragging looks around. T switches
// between the atmospheres: the Earth's, a dusty one like Mars's, and a thick one. F1 shows or
// hides the panel of statistics and debug views.
//
// With --refine, the generator builds each tile on its parent's heights, evaluating only the
// parent's finest octaves again and its own, instead of summing every octave for every tile.
//
// With --check, the sample runs hidden: it lands at a place on the ground, waits for the deepest
// tiles, and checks that they are there, that height queries and picking give the generator's
// terrain under the walker, that the terrain is the same when generated again, and what it
// draws, from the ground and from orbit. It exits with 1 on a failure. --save writes the images
// from the ground and from orbit into a directory, as PPM files.

#define GLFW_INCLUDE_NONE
#include "glfw_controls.hpp"
#include "navigation.hpp"
#include "overlay.hpp"
#include "sample_camera.hpp"
#include "sample_check.hpp"
#include "stars.hpp"
#include "surface.hpp"
#include "terrain.hpp"
#include <imgui_impl_opengl3.h>

#include <vgl/defaults.hpp>
#include <vgl/gl.hpp>
#include <vgl/vgl.hpp>

#include <GLFW/glfw3.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <imgui_impl_glfw.h>
#include <limits>
#include <numbers>
#include <string>
#include <thread>
#include <vector>

namespace
{

using sample::field_of_view;

using GLenum = std::uint32_t;
using GLint = std::int32_t;
using GLuint = std::uint32_t;
using GLsizei = std::int32_t;

constexpr GLenum GL_DEPTH_BUFFER_BIT = 0x0100;
constexpr GLenum GL_COLOR_BUFFER_BIT = 0x4000;
constexpr GLenum GL_UNSIGNED_BYTE = 0x1401;
constexpr GLenum GL_RGBA = 0x1908;
constexpr GLenum GL_NEAREST = 0x2600;
constexpr GLenum GL_RENDERER = 0x1F01;
constexpr GLenum GL_VERSION = 0x1F02;
constexpr GLenum GL_RGBA8 = 0x8058;
constexpr GLenum GL_DEPTH_COMPONENT24 = 0x81A6;
constexpr GLenum GL_READ_FRAMEBUFFER = 0x8CA8;
constexpr GLenum GL_DRAW_FRAMEBUFFER = 0x8CA9;
constexpr GLenum GL_FRAMEBUFFER_COMPLETE = 0x8CD5;
constexpr GLenum GL_COLOR_ATTACHMENT0 = 0x8CE0;
constexpr GLenum GL_DEPTH_ATTACHMENT = 0x8D00;
constexpr GLenum GL_FRAMEBUFFER = 0x8D40;
constexpr GLenum GL_RENDERBUFFER = 0x8D41;

// The OpenGL the host itself uses: its framebuffer, clearing, and reading the checks' images.
struct host_gl
{
    const unsigned char* (*GetString)(GLenum) = nullptr;
    GLenum (*GetError)() = nullptr;
    void (*Viewport)(GLint, GLint, GLsizei, GLsizei) = nullptr;
    void (*ClearColor)(float, float, float, float) = nullptr;
    void (*DepthMask)(std::uint8_t) = nullptr;
    void (*Clear)(GLenum) = nullptr;
    void (*ReadPixels)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void*) = nullptr;
    void (*GenFramebuffers)(GLsizei, GLuint*) = nullptr;
    void (*DeleteFramebuffers)(GLsizei, const GLuint*) = nullptr;
    void (*BindFramebuffer)(GLenum, GLuint) = nullptr;
    GLenum (*CheckFramebufferStatus)(GLenum) = nullptr;
    void (*FramebufferRenderbuffer)(GLenum, GLenum, GLenum, GLuint) = nullptr;
    void (*GenRenderbuffers)(GLsizei, GLuint*) = nullptr;
    void (*DeleteRenderbuffers)(GLsizei, const GLuint*) = nullptr;
    void (*BindRenderbuffer)(GLenum, GLuint) = nullptr;
    void (*RenderbufferStorage)(GLenum, GLenum, GLsizei, GLsizei) = nullptr;
    void (*BlitFramebuffer)(
        GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLenum, GLenum) = nullptr;
};

template <typename F>
void load(F& f, const char* name)
{
    f = reinterpret_cast<F>(glfwGetProcAddress(name));
}

host_gl load_host_gl()
{
    host_gl gl;
    load(gl.GetString, "glGetString");
    load(gl.GetError, "glGetError");
    load(gl.Viewport, "glViewport");
    load(gl.ClearColor, "glClearColor");
    load(gl.DepthMask, "glDepthMask");
    load(gl.Clear, "glClear");
    load(gl.ReadPixels, "glReadPixels");
    load(gl.GenFramebuffers, "glGenFramebuffers");
    load(gl.DeleteFramebuffers, "glDeleteFramebuffers");
    load(gl.BindFramebuffer, "glBindFramebuffer");
    load(gl.CheckFramebufferStatus, "glCheckFramebufferStatus");
    load(gl.FramebufferRenderbuffer, "glFramebufferRenderbuffer");
    load(gl.GenRenderbuffers, "glGenRenderbuffers");
    load(gl.DeleteRenderbuffers, "glDeleteRenderbuffers");
    load(gl.BindRenderbuffer, "glBindRenderbuffer");
    load(gl.RenderbufferStorage, "glRenderbufferStorage");
    load(gl.BlitFramebuffer, "glBlitFramebuffer");
    return gl;
}

vgl_gl_proc get_proc_address(void* /*user_data*/, const char* name)
{
    return reinterpret_cast<vgl_gl_proc>(glfwGetProcAddress(name));
}

// The host's framebuffer, drawn into and then copied to the window.
struct target
{
    GLuint framebuffer = 0;
    GLuint color = 0;
    GLuint depth = 0;
    int width = 0;
    int height = 0;
};

bool target_create(const host_gl& gl, target& t, int width, int height)
{
    t.width = width;
    t.height = height;
    gl.GenRenderbuffers(1, &t.color);
    gl.BindRenderbuffer(GL_RENDERBUFFER, t.color);
    gl.RenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, width, height);
    gl.GenRenderbuffers(1, &t.depth);
    gl.BindRenderbuffer(GL_RENDERBUFFER, t.depth);
    gl.RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
    gl.GenFramebuffers(1, &t.framebuffer);
    gl.BindFramebuffer(GL_FRAMEBUFFER, t.framebuffer);
    gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, t.color);
    gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, t.depth);
    return gl.CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

void target_destroy(const host_gl& gl, target& t)
{
    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
    gl.DeleteFramebuffers(1, &t.framebuffer);
    gl.DeleteRenderbuffers(1, &t.color);
    gl.DeleteRenderbuffers(1, &t.depth);
    t = target{};
}

// ---------------------------------------------------------------------------------------------
// The planet, the camera and walking
// ---------------------------------------------------------------------------------------------

// The planet's ellipsoid: a sphere, as the context has it.
constexpr vgl_ellipsoid planet_shape{planet::radius, 0.0};

// The walker's eye above the ground, and the speeds of walking and running, in metres and
// metres per second.
constexpr double eye_height = 1.7;
constexpr double walk_speed = 1.6;
constexpr double run_speed = 12.0;

struct scene
{
    sample::camera camera;
    sample::debug_settings debug;
    bool walking = false;
    double ground = 0.0;        // The terrain's height under the camera, as last queried.
    vgl_dvec3 sun{};            // Towards the sun along the ECEF axes; zero takes the panel's time.
    std::size_t atmosphere = 0; // Of planet::atmospheres().
};

// A logarithmic depth buffer with a near plane of 5 cm, for an eye close to the ground.
vgl_dmat4 projection_for(double aspect)
{
    return sample::perspective(vgl::degrees_to_radians(field_of_view), aspect, 0.05, 1.0e9);
}

void view_set(vgl::context& ctx, const scene& s, int width, int height)
{
    auto view = vgl::init<vgl_view>();
    view.view_matrix = sample::camera_view_matrix(s.camera);
    view.projection_matrix = projection_for(static_cast<double>(width) / height);
    view.viewport_width = static_cast<std::uint32_t>(width);
    view.viewport_height = static_cast<std::uint32_t>(height);
    view.max_screen_space_error = s.debug.max_error;
    static_cast<void>(ctx.view_set(&view));
}

void clear(const host_gl& gl, const target& t)
{
    gl.BindFramebuffer(GL_FRAMEBUFFER, t.framebuffer);
    gl.Viewport(0, 0, t.width, t.height);
    gl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f); // Space.
    gl.DepthMask(1);
    gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

vgl::result draw(vgl::gl_backend& backend, const scene& s, int width, int height)
{
    const vgl_dmat4 view = sample::camera_view_matrix(s.camera);
    const vgl_dmat4 projection = projection_for(static_cast<double>(width) / height);
    auto info = vgl::init<vgl_gl_draw_info>();
    info.view_matrix = &view;
    info.projection_matrix = &projection;
    if (s.debug.sunlight)
    {
        const bool fixed = s.sun.x != 0.0 || s.sun.y != 0.0 || s.sun.z != 0.0;
        info.sun_direction = fixed ? s.sun : sample::sun_direction(s.debug);
    }
    info.debug_views = sample::debug_views(s.debug);
    info.features = sample::draw_features(s.debug);
    info.contour_interval = s.debug.contour_interval;
    info.earth_rotation_angle =
        sample::earth_rotation_angle(s.debug.time_of_day, s.debug.day_of_year, s.debug.year);
    return backend.draw(&info);
}

// The terrain's height at a place in degrees, from the deepest tile loaded; keeps the last one
// where nothing has loaded yet.
double ground_at(vgl::context& ctx, double latitude, double longitude, double last)
{
    const vgl::expected<vgl::height_sample> h =
        ctx.height_query(vgl::degrees_to_radians(latitude), vgl::degrees_to_radians(longitude));
    return h && std::isfinite(h->height) ? h->height : last;
}

// What the walker stands on: the ground, or with the sea surface drawn, the water where the
// ground lies below it, which the backend raises the terrain to; the eye would be under it.
double footing(const scene& s)
{
    return s.debug.sea ? std::max(s.ground, 0.0) : s.ground;
}

// Walks the camera over the ground for dt seconds with the keys held, along its heading, and
// keeps its eye above the ground.
void walk(vgl::context& ctx, scene& s, const sample::navigation_keys& keys, double dt)
{
    const double speed = keys.shift ? run_speed : walk_speed;
    const double forward = (keys.up ? 1.0 : 0.0) - (keys.down ? 1.0 : 0.0);
    const double right = (keys.right ? 1.0 : 0.0) - (keys.left ? 1.0 : 0.0);
    const double h = vgl::degrees_to_radians(s.camera.heading);
    const double north = (forward * std::cos(h) - right * std::sin(h)) * speed * dt;
    const double east = (forward * std::sin(h) + right * std::cos(h)) * speed * dt;
    sample::camera& c = s.camera;
    const double lat = vgl::degrees_to_radians(c.latitude);
    c.latitude =
        std::clamp(c.latitude + vgl::radians_to_degrees(north / planet::radius), -89.999, 89.999);
    c.longitude = std::remainder(
        c.longitude + vgl::radians_to_degrees(east / (planet::radius * std::cos(lat))), 360.0);
    s.ground = ground_at(ctx, c.latitude, c.longitude, s.ground);
    c.altitude = footing(s) + eye_height;
}

// Lands at the place at the centre of the view, or takes off from the ground.
void toggle_walking(
    vgl::context& ctx, scene& s, sample::globe_navigation& nav, double width, double height)
{
    nav.stop();
    sample::camera& c = s.camera;
    if (s.walking)
    {
        s.walking = false;
        c.altitude = s.ground + 3000.0;
        c.pitch = 45.0;
        return;
    }
    vgl_dvec3 p{};
    if (nav.pick(c, width / 2.0, height / 2.0, p))
    {
        const vgl::expected<vgl_geodetic> g = vgl::ellipsoid_ecef_to_geodetic(planet_shape, p);
        if (g)
        {
            c.latitude = vgl::radians_to_degrees(g->latitude);
            c.longitude = vgl::radians_to_degrees(g->longitude);
        }
    }
    s.walking = true;
    c.pitch = 0.0; // Looking at the horizon.
    s.ground = ground_at(ctx, c.latitude, c.longitude, s.ground);
    c.altitude = footing(s) + eye_height;
}

// The place of the coarsest octaves on a grid of the planet that is nearest 1,800 m high, for the
// check to land on, from the terrain itself so that it does not depend on loading: uplands,
// between the grass and the snow.
sample::camera landing_place()
{
    sample::camera c;
    c.planet = planet_shape;
    double best = std::numeric_limits<double>::infinity();
    for (int lat = -60; lat <= 60; lat += 3)
    {
        for (int lon = -180; lon < 180; lon += 3)
        {
            const auto p = vgl::ellipsoid_geodetic_to_ecef(
                planet_shape,
                {vgl::degrees_to_radians(lat + 0.37), vgl::degrees_to_radians(lon + 0.61), 0.0});
            const double off = std::fabs(planet::height(p->x, p->y, p->z, 0, 6) - 1800.0);
            if (off < best)
            {
                best = off;
                c.latitude = lat + 0.37;
                c.longitude = lon + 0.61;
            }
        }
    }
    c.pitch = 10.0; // A little below the horizon, at the ground ahead.
    c.heading = 30.0;
    return c;
}

// ---------------------------------------------------------------------------------------------
// The check
// ---------------------------------------------------------------------------------------------

// The sun over a camera's place in the morning, 45 degrees up in the east.
vgl_dvec3 morning_sun(const sample::camera& c)
{
    const double lat = vgl::degrees_to_radians(c.latitude);
    const double lon = vgl::degrees_to_radians(c.longitude);
    const vgl_dvec3 up{std::cos(lat) * std::cos(lon), std::cos(lat) * std::sin(lon), std::sin(lat)};
    const vgl_dvec3 east{-std::sin(lon), std::cos(lon), 0.0};
    return {up.x + east.x, up.y + east.y, up.z + east.z};
}

struct options
{
    bool check = false;
    bool refine = false;
    std::string save; // A directory for the check's images.
};

int failures = 0;

void expect(bool ok, const char* what)
{
    std::printf("%s: %s\n", ok ? "ok    " : "FAILED", what);
    failures += ok ? 0 : 1;
}

// Runs frames until the work for the view is done: nothing generating, building or waiting.
void settle(const host_gl& gl, vgl::context& ctx, vgl::gl_backend& backend, scene& s, target& t)
{
    int quiet = 0;
    for (int frame = 0; frame < 20000 && quiet < 10; ++frame)
    {
        view_set(ctx, s, t.width, t.height);
        static_cast<void>(ctx.update());
        clear(gl, t);
        static_cast<void>(draw(backend, s, t.width, t.height));
        const vgl_context_statistics st = ctx.statistics_get();
        const bool busy = st.tiles_decoding != 0 || st.meshes_building != 0 ||
                          st.meshes_waiting != 0 || st.tiles_selected == 0;
        quiet = busy ? 0 : quiet + 1;
    }
}

// The first byte of a pixel of an image read back, RGBA rows from the bottom.
std::size_t pixel_index(const target& t, int x, int y)
{
    return (static_cast<std::size_t>(y) * static_cast<std::size_t>(t.width) +
            static_cast<std::size_t>(x)) *
           4;
}

std::vector<std::uint8_t> read_image(const host_gl& gl, const target& t)
{
    std::vector<std::uint8_t> pixels(pixel_index(t, 0, t.height));
    gl.BindFramebuffer(GL_FRAMEBUFFER, t.framebuffer);
    gl.ReadPixels(0, 0, t.width, t.height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    return pixels;
}

// The share of pixels in rows from y0 to y1 (from the bottom), and columns from x0 to x1, that
// are not the clear colour.
double drawn_share(
    const std::vector<std::uint8_t>& img, const target& t, int y0, int y1, int x0 = 0, int x1 = -1)
{
    std::size_t drawn = 0;
    std::size_t all = 0;
    for (int y = y0; y < y1; ++y)
    {
        for (int x = x0; x < (x1 < 0 ? t.width : x1); ++x)
        {
            const std::size_t k = pixel_index(t, x, y);
            drawn += img[k] + img[k + 1] + img[k + 2] > 12 ? 1u : 0u;
            ++all;
        }
    }
    return static_cast<double>(drawn) / static_cast<double>(std::max<std::size_t>(all, 1));
}

void save_ppm(const std::string& path, const std::vector<std::uint8_t>& img, const target& t)
{
    std::ofstream out(path, std::ios::binary);
    out << "P6\n" << t.width << ' ' << t.height << "\n255\n";
    for (int y = t.height - 1; y >= 0; --y)
    {
        for (int x = 0; x < t.width; ++x)
        {
            const std::size_t k = pixel_index(t, x, y);
            out.write(reinterpret_cast<const char*>(&img[k]), 3);
        }
    }
}

// Adds the generator's pack to the context.
vgl::expected<vgl::pack> add_terrain(vgl::context& ctx, const vgl_generator_interface& table)
{
    auto info = vgl::init<vgl_generator_pack_create_info>();
    info.max_level = planet::max_level;
    info.tile_size = planet::tile_size;
    info.min_height = -planet::height_bound;
    info.max_height = planet::height_bound;
    info.attribution = "Procedural terrain (vgl planet sample)";
    info.generator = &table;
    return vgl::pack::create_generated(ctx, info);
}

int run_check(const options& o,
              const host_gl& gl,
              vgl::context& ctx,
              planet::terrain_generator& generator,
              vgl::pack& terrain)
{
    auto info = vgl::init<vgl_gl_backend_create_info>();
    info.depth_convention = VGL_DEPTH_CONVENTION_LOGARITHMIC;
    info.get_proc_address = get_proc_address;
    vgl::expected<vgl::gl_backend> backend = vgl::gl_backend::create(ctx, info);
    if (!backend)
    {
        std::fprintf(stderr, "could not create the backend\n");
        return 1;
    }
    static_cast<void>(backend->stars_set(sample::sky_stars()));
    // The surface's materials, where there is no imagery: all of the planet.
    planet::surface surface;
    planet::surface_make(surface);
    if (backend->materials_set(&surface.info) != vgl::result::success)
    {
        std::fprintf(stderr, "could not set the surface's materials\n");
        return 1;
    }
    target t;
    if (!target_create(gl, t, 640, 360))
    {
        std::fprintf(stderr, "could not create the framebuffer\n");
        return 1;
    }
    scene s;
    s.debug.atmosphere = true;
    s.debug.stars = true;
    s.debug.sea = true;
    s.camera = landing_place();
    s.sun = morning_sun(s.camera);

    // The context's planet.
    const vgl_ellipsoid e = ctx.ellipsoid_get();
    expect(e.semi_major_axis == planet::radius && e.flattening == 0.0,
           "the context's ellipsoid is the planet's sphere");
    const auto [low, high] = ctx.height_range_get();
    expect(low == -planet::height_bound && high == planet::height_bound,
           "the context's height range is the generator's");

    // On the ground: the walker's eye 1.7 m above it, once the deepest tiles are in.
    const auto start = std::chrono::steady_clock::now();
    for (int round = 0; round < 4; ++round)
    {
        s.ground = ground_at(ctx, s.camera.latitude, s.camera.longitude, s.ground);
        s.camera.altitude = footing(s) + eye_height;
        settle(gl, ctx, *backend, s, t);
    }
    const double seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::printf("landed in %.1f s: %llu tiles generated, %.2f ms each on a task thread%s\n",
                seconds,
                static_cast<unsigned long long>(generator.tiles()),
                1000.0 * generator.seconds() /
                    static_cast<double>(std::max<std::uint64_t>(generator.tiles(), 1)),
                generator.refines() ? ", refining their parents" : "");
    expect(generator.deepest() == planet::max_level,
           "the deepest level is generated under the walker");

    const sample::camera& c = s.camera;
    const vgl::expected<vgl::height_sample> h =
        ctx.height_query(vgl::degrees_to_radians(c.latitude), vgl::degrees_to_radians(c.longitude));
    const auto at = vgl::ellipsoid_geodetic_to_ecef(
        planet_shape,
        {vgl::degrees_to_radians(c.latitude), vgl::degrees_to_radians(c.longitude), 0.0});
    const double expected = planet::height_at_level(at->x, at->y, at->z, planet::max_level);
    const bool final = h && h->status == vgl::result::success;
    std::printf("ground under the walker: %.3f m, the generator's %.3f m\n",
                final ? h->height : 0.0,
                expected);
    // Refining, the terrain is the parents' interpolated heights plus the finer octaves, which
    // differs from the octaves' sum by the interpolation's error at each of the 17 levels, a
    // few metres in all: it is held only to stay close.
    expect(final && std::fabs(h->height - expected) < (generator.refines() ? 20.0 : 0.05),
           "height queries give the generator's terrain under the walker");

    // Picking straight down from the eye meets the ground the eye stands on.
    const vgl_dvec3 eye = sample::camera_eye(c);
    const double r = std::sqrt(sample::dot(eye, eye));
    const vgl_dvec3 down{-eye.x / r, -eye.y / r, -eye.z / r};
    const vgl::expected<vgl::ray_query_result> hit = ctx.ray_query(eye, down);
    expect(hit && hit->status == vgl::result::success &&
               std::fabs(hit->hit.distance - eye_height) < 0.05,
           "a ray down from the eye meets the ground 1.7 m below");

    // What it draws: the ground below the horizon, and the sky above it.
    const std::vector<std::uint8_t> ground_image = read_image(gl, t);
    if (!o.save.empty())
    {
        save_ppm(o.save + "/ground.ppm", ground_image, t);
    }
    expect(drawn_share(ground_image, t, 0, t.height / 3) > 0.99,
           "the ground fills the bottom of the view");
    expect(drawn_share(ground_image, t, t.height * 5 / 6, t.height) > 0.99,
           "the sky fills the top of the view");

    // Other atmospheres: an invalid one is refused; the dusty one turns the sky redder than the
    // Earth's, over the same ground.
    {
        vgl_atmosphere wrong = planet::atmospheres()[1].atmosphere;
        wrong.mie_extinction = wrong.mie_scattering / 2.0;
        expect(backend->atmosphere_set(&wrong) == vgl::result::invalid_argument,
               "an atmosphere whose haze absorbs less than nothing is refused");
        const auto redness = [&](const std::vector<std::uint8_t>& img) {
            double red = 0.0;
            double blue = 0.0;
            for (int y = t.height * 5 / 6; y < t.height; ++y)
            {
                for (int x = 0; x < t.width; ++x)
                {
                    const std::size_t k = pixel_index(t, x, y);
                    red += img[k];
                    blue += img[k + 2];
                }
            }
            return red / std::max(blue, 1.0);
        };
        const double earth_red = redness(ground_image);
        const auto choices = planet::atmospheres();
        for (std::size_t i = 1; i < choices.size(); ++i)
        {
            expect(backend->atmosphere_set(&choices[i].atmosphere) == vgl::result::success,
                   "the atmosphere is set");
            clear(gl, t);
            static_cast<void>(draw(*backend, s, t.width, t.height));
            const std::vector<std::uint8_t> image = read_image(gl, t);
            if (!o.save.empty())
            {
                save_ppm(o.save + "/ground-" + choices[i].name + ".ppm", image, t);
            }
            if (i == 1)
            {
                std::printf("sky red to blue: %.2f with the Earth's air, %.2f dusty\n",
                            earth_red,
                            redness(image));
                expect(redness(image) > 1.5 * earth_red,
                       "the dusty sky is redder than the Earth's");
            }
        }
        expect(backend->atmosphere_set(nullptr) == vgl::result::success,
               "the Earth's atmosphere is set again");
    }

    // As a person does: from the air, land at the centre of the view and walk off at once, in
    // real time, without waiting for the tiles. Over deep water, which the sea surface covers:
    // the coarse tiles drawn until the walker's own arrive have triangles that pass under and
    // behind the eye, which the logarithmic depth must clip at the camera's plane, or the water
    // around the walker goes missing.
    // In a wide view, as on a desktop's screen, where the old clipping left the bottom empty.
    {
        target wide;
        expect(target_create(gl, wide, 2000, 800), "the wide framebuffer is created");
        sample::globe_navigation nav;
        nav.viewport(wide.width, wide.height, field_of_view);
        nav.terrain(ctx.get());
        scene w = s;
        w.walking = false;
        w.camera.latitude = -5.4;
        w.camera.longitude = -12.23;
        w.camera.heading = 84.0;
        w.camera.altitude = 20000.0;
        w.camera.pitch = 60.0;
        w.sun = morning_sun(w.camera);
        settle(gl, ctx, *backend, w, wide);
        toggle_walking(ctx, w, nav, wide.width, wide.height);
        sample::navigation_keys keys;
        keys.up = true;
        double worst = 1.0;
        int worst_frame = -1;
        for (int frame = 0; frame < 240; ++frame)
        {
            walk(ctx, w, keys, 1.0 / 60.0);
            view_set(ctx, w, wide.width, wide.height);
            static_cast<void>(ctx.update());
            clear(gl, wide);
            static_cast<void>(draw(*backend, w, wide.width, wide.height));
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            if (frame % 15 == 14)
            {
                const std::vector<std::uint8_t> img = read_image(gl, wide);
                const double share = drawn_share(img, wide, 0, wide.height / 4);
                if (share < worst)
                {
                    worst = share;
                    worst_frame = frame;
                    if (!o.save.empty())
                    {
                        save_ppm(o.save + "/walk-worst.ppm", img, wide);
                    }
                }
            }
        }
        const vgl::expected<vgl::height_sample> g =
            ctx.height_query(vgl::degrees_to_radians(w.camera.latitude),
                             vgl::degrees_to_radians(w.camera.longitude));
        std::printf("walked: the ground fills at least %.0f%% of the bottom (frame %d); %.2f m "
                    "above the water at the end, %.0f m deep\n",
                    100.0 * worst,
                    worst_frame,
                    w.camera.altitude,
                    g ? -g->height : 0.0);
        expect(worst > 0.95, "the water stays under a walker who lands on it and walks at once");
        target_destroy(gl, wide);
        gl.BindFramebuffer(GL_FRAMEBUFFER, t.framebuffer);
    }

    // Generated again from scratch, the terrain is the same.
    terrain.reset();
    vgl_generator_interface table = generator.c_interface();
    vgl::expected<vgl::pack> again = add_terrain(ctx, table);
    vgl::expected<vgl::height_sample> h2 =
        ctx.height_query(vgl::degrees_to_radians(c.latitude), vgl::degrees_to_radians(c.longitude));
    // Generating a tile takes longer than an update, so wait by the clock: up to a minute.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while (h2 && h2->status == vgl::result::not_ready &&
           std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        static_cast<void>(ctx.update());
        h2 = ctx.height_query(vgl::degrees_to_radians(c.latitude),
                              vgl::degrees_to_radians(c.longitude));
    }
    expect(again && h2 && final && h2->status == vgl::result::success && h2->height == h->height,
           "the terrain is the same when generated again");

    // From the air, 15 km above the ground, the land around.
    s.camera.altitude = s.ground + 15000.0;
    s.camera.pitch = 25.0;
    settle(gl, ctx, *backend, s, t);
    const std::vector<std::uint8_t> aerial_image = read_image(gl, t);
    if (!o.save.empty())
    {
        save_ppm(o.save + "/aerial.ppm", aerial_image, t);
    }
    expect(drawn_share(aerial_image, t, 0, t.height / 3) > 0.99, "the land shows from the air");

    // From orbit, the whole planet.
    s.camera.altitude = 3.0e6;
    s.camera.pitch = 90.0;
    settle(gl, ctx, *backend, s, t);
    const std::vector<std::uint8_t> orbit_image = read_image(gl, t);
    if (!o.save.empty())
    {
        save_ppm(o.save + "/orbit.ppm", orbit_image, t);
    }
    expect(drawn_share(orbit_image,
                       t,
                       t.height * 2 / 5,
                       t.height * 3 / 5,
                       t.width * 9 / 20,
                       t.width * 11 / 20) > 0.99,
           "the planet shows from orbit");
    expect(gl.GetError() == 0, "OpenGL reports no error");

    target_destroy(gl, t);
    std::printf(failures == 0 ? "all checks passed\n" : "%d check(s) failed\n", failures);
    return failures == 0 ? 0 : 1;
}

// ---------------------------------------------------------------------------------------------
// Interactive
// ---------------------------------------------------------------------------------------------

int run_interactive(GLFWwindow* window,
                    const host_gl& gl,
                    vgl::context& ctx,
                    const planet::terrain_generator& generator)
{
    scene s;
    s.debug.atmosphere = true;
    s.debug.stars = true;
    s.debug.sea = true;
    s.camera.planet = planet_shape;
    s.camera.altitude = 3.0e6;
    // Over the place where the sun is overhead, at the panel's time.
    {
        const vgl_dvec3 sun = sample::normalize(sample::sun_direction(s.debug));
        s.camera.latitude = vgl::radians_to_degrees(std::asin(sun.z));
        s.camera.longitude = vgl::radians_to_degrees(std::atan2(sun.y, sun.x));
    }

    auto info = vgl::init<vgl_gl_backend_create_info>();
    info.depth_convention = VGL_DEPTH_CONVENTION_LOGARITHMIC;
    info.get_proc_address = get_proc_address;
    vgl::expected<vgl::gl_backend> backend = vgl::gl_backend::create(ctx, info);
    if (!backend)
    {
        std::fprintf(stderr, "could not create the backend\n");
        return 1;
    }
    static_cast<void>(backend->stars_set(sample::sky_stars()));
    // The surface's materials, where there is no imagery: all of the planet.
    planet::surface surface;
    planet::surface_make(surface);
    if (backend->materials_set(&surface.info) != vgl::result::success)
    {
        std::fprintf(stderr, "could not set the surface's materials\n");
        return 1;
    }

    sample::overlay ui;
    sample::globe_navigation nav;
    nav.terrain(ctx.get());
    sample::glfw_controls controls;
    controls.camera = &s.camera;
    controls.debug = &s.debug;
    controls.ui = &ui;
    controls.nav = &nav;
    controls.earth_places = false;
    // G lands and takes off; the window's size is the cursor's.
    // T switches the atmosphere.
    struct walk_toggle
    {
        GLFWwindow* window;
        vgl::context* ctx;
        scene* s;
        sample::globe_navigation* nav;
        sample::glfw_controls* controls;
        vgl::gl_backend* backend;
    } toggle{window, &ctx, &s, &nav, &controls, &*backend};
    controls.key_user_data = &toggle;
    controls.on_key = [](void* user, int key) {
        auto* w = static_cast<walk_toggle*>(user);
        if (key == GLFW_KEY_T)
        {
            const auto choices = planet::atmospheres();
            w->s->atmosphere = (w->s->atmosphere + 1) % choices.size();
            static_cast<void>(w->backend->atmosphere_set(&choices[w->s->atmosphere].atmosphere));
            return;
        }
        if (key != GLFW_KEY_G)
        {
            return;
        }
        int width = 0;
        int height = 0;
        glfwGetWindowSize(w->window, &width, &height);
        toggle_walking(*w->ctx, *w->s, *w->nav, width, height);
        w->controls->walking = w->s->walking;
    };
    sample::controls_install(window, &controls);
    sample::overlay::backend imgui;
    imgui.user_data = window;
    imgui.init = [](void* user) {
        return ImGui_ImplGlfw_InitForOpenGL(static_cast<GLFWwindow*>(user), true) &&
               ImGui_ImplOpenGL3_Init("#version 330 core");
    };
    imgui.new_frame = [](void*) {
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
    };
    imgui.render = [](void*) { ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData()); };
    imgui.shutdown = [](void*) {
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplGlfw_Shutdown();
    };
    if (!ui.init(imgui))
    {
        std::fprintf(stderr, "could not set up the overlay\n");
        return 1;
    }
    sample::panel_info panel;
    panel.api = reinterpret_cast<const char*>(gl.GetString(GL_VERSION));
    panel.device = reinterpret_cast<const char*>(gl.GetString(GL_RENDERER));
    panel.depth = "logarithmic";

    target t;
    auto last = std::chrono::steady_clock::now();
    auto last_title = last;
    while (glfwWindowShouldClose(window) == 0)
    {
        glfwPollEvents();
        int width = 0;
        int height = 0;
        glfwGetFramebufferSize(window, &width, &height);
        if (width == 0 || height == 0)
        {
            glfwWaitEvents();
            continue;
        }
        if (width != t.width || height != t.height)
        {
            if (t.framebuffer != 0)
            {
                target_destroy(gl, t);
            }
            target_create(gl, t, width, height);
        }
        int window_width = 0;
        int window_height = 0;
        glfwGetWindowSize(window, &window_width, &window_height);
        nav.viewport(window_width, window_height, field_of_view);
        const auto now = std::chrono::steady_clock::now();
        const double dt = std::chrono::duration<double>(now - last).count();
        last = now;
        const sample::navigation_keys keys = sample::controls_keys(window, controls);
        if (s.walking)
        {
            walk(ctx, s, keys, dt);
        }
        else
        {
            s.ground = ground_at(ctx, s.camera.latitude, s.camera.longitude, s.ground);
            nav.ground(s.ground);
            s.camera.altitude = std::max(s.camera.altitude, s.ground + 20.0);
            nav.update(dt, keys, s.camera);
        }
        if (s.debug.contour_auto)
        {
            s.debug.contour_interval = sample::contour_interval_for(s.camera.altitude - s.ground);
        }

        view_set(ctx, s, width, height);
        static_cast<void>(ctx.update());
        clear(gl, t);
        static_cast<void>(draw(*backend, s, width, height));
        gl.BindFramebuffer(GL_READ_FRAMEBUFFER, t.framebuffer);
        gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        gl.BlitFramebuffer(
            0, 0, width, height, 0, 0, width, height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);

        const double aspect = static_cast<double>(width) / height;
        panel.live = s.camera;
        panel.frozen = s.camera;
        panel.focus_strength = 0.0;
        double strength = 0.0;
        if (!s.walking && nav.focus(s.camera, panel.focus_x, panel.focus_y, strength))
        {
            panel.focus_strength = strength;
        }
        panel.credits = ctx.attribution_get();
        ui.frame(ctx.statistics_get(),
                 panel,
                 dt,
                 sample::camera_view_matrix(s.camera),
                 projection_for(aspect),
                 sample::frustum_of(s.camera, field_of_view, aspect, planet::radius),
                 s.debug);
        ui.render();
        glfwSwapBuffers(window);

        if (std::chrono::duration<double>(now - last_title).count() >= 0.5)
        {
            std::array<char, 256> title{};
            const double above = s.camera.altitude - footing(s);
            std::snprintf(title.data(),
                          title.size(),
                          "vgl planet - %s - %s air (T) - %.1f %s above the ground - %llu "
                          "tiles generated, %.1f ms each",
                          s.walking ? "walking (G takes off)" : "flying (G lands)",
                          planet::atmospheres()[s.atmosphere].name,
                          above >= 1000.0 ? above / 1000.0 : above,
                          above >= 1000.0 ? "km" : "m",
                          static_cast<unsigned long long>(generator.tiles()),
                          1000.0 * generator.seconds() /
                              static_cast<double>(std::max<std::uint64_t>(generator.tiles(), 1)));
            glfwSetWindowTitle(window, title.data());
            last_title = now;
        }
    }
    if (t.framebuffer != 0)
    {
        target_destroy(gl, t);
    }
    return 0;
}

bool parse(int argc, char** argv, options& o)
{
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--check") == 0)
        {
            o.check = true;
        }
        else if (std::strcmp(argv[i], "--refine") == 0)
        {
            o.refine = true;
        }
        else if (std::strcmp(argv[i], "--save") == 0 && i + 1 < argc)
        {
            o.save = argv[++i];
        }
        else
        {
            return false;
        }
    }
    return true;
}

} // namespace

int main(int argc, char** argv)
{
    options o;
    if (!parse(argc, argv, o))
    {
        std::fprintf(stderr, "usage: vgl-planet [--refine] [--check] [--save <directory>]\n");
        return 2;
    }
    glfwSetErrorCallback(
        [](int, const char* message) { std::fprintf(stderr, "glfw: %s\n", message); });
    if (glfwInit() == 0)
    {
        return 1;
    }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
    if (o.check)
    {
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    }
    GLFWwindow* window = glfwCreateWindow(1280, 720, "vgl planet", nullptr, nullptr);
    if (window == nullptr)
    {
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
    const host_gl gl = load_host_gl();
    std::printf("%s\n%s\n\n",
                reinterpret_cast<const char*>(gl.GetString(GL_VERSION)),
                reinterpret_cast<const char*>(gl.GetString(GL_RENDERER)));

    // The thread pool generates the tiles and builds their meshes; there is nothing to read.
    vgl::expected<vgl::thread_pool> pool = vgl::thread_pool::create();
    if (!pool)
    {
        std::fprintf(stderr, "could not create the thread pool\n");
        return 1;
    }
    const vgl_task_interface tasks = pool->task_interface_get();
    auto info = vgl::init<vgl_context_create_info>();
    info.tasks = &tasks;
    info.ellipsoid = &planet_shape;
    // Walking needs many deep tiles in view at once, more than the defaults hold.
    info.cpu_budget = 1024ull * 1024 * 1024;
    info.gpu_budget = 1024ull * 1024 * 1024;
    info.log_level = VGL_LOG_LEVEL_INFO;
    info.log = [](void*, vgl_log_level, const char* message) {
        std::fprintf(stderr, "vgl: %s\n", message);
    };
    vgl::expected<vgl::context> ctx = vgl::context::create(&info);
    if (!ctx)
    {
        std::fprintf(
            stderr, "could not create the context: %s\n", vgl::result_name_get(ctx.error()));
        return 1;
    }
    planet::terrain_generator generator(o.refine);
    const vgl_generator_interface table = generator.c_interface();
    vgl::expected<vgl::pack> terrain = add_terrain(*ctx, table);
    if (!terrain)
    {
        std::fprintf(
            stderr, "could not add the terrain: %s\n", vgl::result_name_get(terrain.error()));
        return 1;
    }

    const int code = o.check ? run_check(o, gl, *ctx, generator, *terrain)
                             : run_interactive(window, gl, *ctx, generator);

    // The packs and the context go before the pool, whose threads run their tasks, and the
    // generator after the context, which calls it until then.
    terrain->reset();
    ctx->reset();
    pool->reset();
    glfwDestroyWindow(window);
    glfwTerminate();
    return code;
}
