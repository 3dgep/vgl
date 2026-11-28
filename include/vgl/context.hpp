// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeremiah van Oosten
//
// C++ wrapper for vgl/context.h (docs/c-api.md, section 16).

#ifndef VGL_CONTEXT_HPP
#define VGL_CONTEXT_HPP

#include <vgl/base.hpp>
#include <vgl/context.h>
#include <vgl/foundation.hpp>
#include <vgl/render.h>

#include <cassert>
#include <cstdint>
#include <limits>
#include <span>
#include <utility>
#include <vector>

namespace vgl
{

enum class pack_state : std::int32_t
{
    loading = VGL_PACK_STATE_LOADING,
    ready = VGL_PACK_STATE_READY,
    failed = VGL_PACK_STATE_FAILED,
};

enum class height_reference : std::int32_t
{
    ellipsoid = VGL_HEIGHT_REFERENCE_ELLIPSOID,
    mean_sea_level = VGL_HEIGHT_REFERENCE_MEAN_SEA_LEVEL,
};

// Base class for terrain generators (vgl_generator_interface). Derive from it and pass
// c_interface() as vgl_generator_pack_create_info::generator. The object must stay alive until
// on_destroy is called, after its pack is destroyed.
class generator
{
public:
    generator() = default;
    generator(const generator&) = delete;
    generator& operator=(const generator&) = delete;
    generator(generator&&) = delete;
    generator& operator=(generator&&) = delete;
    virtual ~generator() = default;

    // Fills out_heights with the height of each of the request's samples; see
    // vgl_generator_interface::generate. Called on task threads, several at once. Must not
    // throw.
    virtual result generate(const vgl_generator_request& request, float* out_heights) noexcept = 0;

    // Called once, when the library no longer uses the generator, on the context's thread.
    virtual void on_destroy() noexcept {}

    // C table whose entries forward to this object.
    [[nodiscard]] vgl_generator_interface c_interface() noexcept
    {
        vgl_generator_interface table{};
        table.version = VGL_GENERATOR_INTERFACE_VERSION;
        table.user_data = this;
        table.generate = &generate_thunk;
        table.destroy = &destroy_thunk;
        return table;
    }

private:
    static vgl_result
    generate_thunk(void* user_data, const vgl_generator_request* request, float* out_heights)
    {
        return static_cast<vgl_result>(
            static_cast<generator*>(user_data)->generate(*request, out_heights));
    }

    static void destroy_thunk(void* user_data) { static_cast<generator*>(user_data)->on_destroy(); }
};

// A height from context::height_query. status is result::success when the height is final,
// or result::not_ready while finer data loads; height is NaN until any data has loaded.
struct height_sample
{
    double height = std::numeric_limits<double>::quiet_NaN();
    result status = result::not_ready;
};

// Where a ray meets the terrain, from context::ray_query. status is result::success when the
// hit is final, or result::not_ready while finer data at it loads.
struct ray_query_result
{
    vgl_ray_hit hit = init<vgl_ray_hit>();
    result status = result::not_ready;
};

// The texture formats a consumer can sample (vgl_texture_format).
enum class texture_format : std::int32_t
{
    rgba8 = VGL_TEXTURE_FORMAT_RGBA8,
    rgba8_srgb = VGL_TEXTURE_FORMAT_RGBA8_SRGB,
    bc1 = VGL_TEXTURE_FORMAT_BC1,
    bc7 = VGL_TEXTURE_FORMAT_BC7,
    etc2_rgb8 = VGL_TEXTURE_FORMAT_ETC2_RGB8,
    astc_4x4 = VGL_TEXTURE_FORMAT_ASTC_4X4,
};

static_assert(sizeof(texture_format) == sizeof(vgl_texture_format));

struct pack_status
{
    pack_state state = pack_state::loading;
    result failure = result::success;
};

// Where an ECEF position appears in a view's viewport: x and y in pixels from its top left, y
// downwards, and the clip-space w, the distance along the view axis for a perspective
// projection (vgl_view_project). Behind the camera is result::not_found.
[[nodiscard]] inline expected<vgl_dvec3> view_project(const vgl_view& view,
                                                      const vgl_dvec3& position) noexcept
{
    vgl_dvec3 window{};
    const auto r = static_cast<result>(vgl_view_project(&view, &position, &window));
    if (failed(r))
    {
        return unexpected(r);
    }
    return window;
}

// Where a geodetic position (radians, height above the ellipsoid) appears in a view's
// viewport, on an ellipsoid, WGS84 by default (vgl_view_geodetic_project).
[[nodiscard]] inline expected<vgl_dvec3>
view_geodetic_project(const vgl_view& view,
                      const vgl_geodetic& geodetic,
                      const vgl_ellipsoid* ellipsoid = nullptr) noexcept
{
    vgl_dvec3 window{};
    const auto r =
        static_cast<result>(vgl_view_geodetic_project(&view, ellipsoid, &geodetic, &window));
    if (failed(r))
    {
        return unexpected(r);
    }
    return window;
}

// Owns a vgl_context.
class context
{
public:
    context() noexcept = default;
    explicit context(vgl_context* handle) noexcept : handle_(handle) {}
    context(const context&) = delete;
    context& operator=(const context&) = delete;
    context(context&& other) noexcept : handle_(other.release()) {}
    context& operator=(context&& other) noexcept
    {
        if (this != &other)
        {
            reset(other.release());
        }
        return *this;
    }
    ~context() { reset(); }

    // Creates a context. info may be null for all defaults.
    [[nodiscard]] static expected<context>
    create(const vgl_context_create_info* info = nullptr) noexcept
    {
        vgl_context* handle = nullptr;
        const auto r = static_cast<result>(vgl_context_create(info, &handle));
        if (failed(r))
        {
            return unexpected(r);
        }
        return context(handle);
    }

    [[nodiscard]] vgl_context* get() const noexcept { return handle_; }
    [[nodiscard]] explicit operator bool() const noexcept { return handle_ != nullptr; }

    [[nodiscard]] vgl_context* release() noexcept { return std::exchange(handle_, nullptr); }

    void reset(vgl_context* handle = nullptr) noexcept
    {
        static_cast<void>(vgl_context_destroy(std::exchange(handle_, handle)));
    }

    // Sets the view that update selects tiles for; null stops selection.
    [[nodiscard]] result view_set(const vgl_view* view) noexcept
    {
        return static_cast<result>(vgl_context_view_set(handle_, view));
    }

    // The view set with view_set, or result::not_found without one.
    [[nodiscard]] expected<vgl_view> view_get() const noexcept
    {
        auto view = init<vgl_view>();
        const auto r = static_cast<result>(vgl_context_view_get(handle_, &view));
        if (r != result::success)
        {
            return unexpected(r);
        }
        return view;
    }

    // The allocator of the context: the host's, or the C heap's. The context must be valid.
    [[nodiscard]] vgl_allocator_interface allocator_get() const noexcept
    {
        vgl_allocator_interface table{};
        assert(handle_ != nullptr);
        static_cast<void>(vgl_context_allocator_get(handle_, &table));
        return table;
    }

    // The reference ellipsoid of the context. The context must be valid.
    [[nodiscard]] vgl_ellipsoid ellipsoid_get() const noexcept
    {
        vgl_ellipsoid e{};
        assert(handle_ != nullptr);
        static_cast<void>(vgl_context_ellipsoid_get(handle_, &e));
        return e;
    }

    // The heights between which the terrain lies, lowest first. The context must be valid.
    [[nodiscard]] std::pair<double, double> height_range_get() const noexcept
    {
        std::pair<double, double> range{};
        assert(handle_ != nullptr);
        static_cast<void>(vgl_context_height_range_get(handle_, &range.first, &range.second));
        return range;
    }

    // Passes a message to the context's log callback.
    [[nodiscard]] result log(log_level level, const char* message) const noexcept
    {
        return static_cast<result>(
            vgl_context_log(handle_, static_cast<vgl_log_level>(level), message));
    }

    // The texture formats the consumer can sample, most preferred first (vgl/render.h).
    [[nodiscard]] result texture_formats_set(std::span<const texture_format> formats) noexcept
    {
        // The two enumerations have the same size and values.
        return static_cast<result>(vgl_context_texture_formats_set(
            handle_,
            reinterpret_cast<const vgl_texture_format*>(formats.data()),
            static_cast<std::uint32_t>(formats.size())));
    }

    // The credits of the data in view, each line once (vgl_context_attribution_get). The
    // strings stay valid until the pack they come from is destroyed. Empty when the context
    // is not valid. Throws std::bad_alloc if the vector cannot be allocated.
    [[nodiscard]] std::vector<const char*> attribution_get() const
    {
        std::uint32_t count = 0;
        if (vgl_context_attribution_get(handle_, &count, nullptr) != VGL_RESULT_SUCCESS ||
            count == 0)
        {
            return {};
        }
        std::vector<const char*> lines(count);
        static_cast<void>(vgl_context_attribution_get(handle_, &count, lines.data()));
        lines.resize(count);
        return lines;
    }

    // What the context holds and does. The context must be valid.
    [[nodiscard]] vgl_context_statistics statistics_get() const noexcept
    {
        auto s = init<vgl_context_statistics>();
        assert(handle_ != nullptr);
        static_cast<void>(vgl_context_statistics_get(handle_, &s));
        return s;
    }

    // Forgets every render resource, after the consumer lost them (vgl/render.h).
    [[nodiscard]] result resources_reset() noexcept
    {
        return static_cast<result>(vgl_context_resources_reset(handle_));
    }

    // Takes completed work, decodes within the time budget, and selects tiles for the view.
    // info may be null.
    [[nodiscard]] result update(const vgl_update_info* info = nullptr) noexcept
    {
        return static_cast<result>(vgl_context_update(handle_, info));
    }

    // Picking: where a ray in ECEF meets the terrain. A miss is result::not_found.
    [[nodiscard]] expected<ray_query_result> ray_query(const vgl_dvec3& origin,
                                                       const vgl_dvec3& direction) noexcept
    {
        ray_query_result q;
        q.status = static_cast<result>(vgl_context_ray_query(handle_, &origin, &direction, &q.hit));
        if (failed(q.status))
        {
            return unexpected(q.status);
        }
        return q;
    }

    // Latitude and longitude in radians.
    [[nodiscard]] expected<height_sample>
    height_query(double latitude,
                 double longitude,
                 height_reference reference = height_reference::ellipsoid) noexcept
    {
        height_sample sample;
        sample.status = static_cast<result>(
            vgl_context_height_query(handle_,
                                     latitude,
                                     longitude,
                                     static_cast<vgl_height_reference>(reference),
                                     &sample.height));
        if (failed(sample.status))
        {
            return unexpected(sample.status);
        }
        return sample;
    }

private:
    vgl_context* handle_ = nullptr;
};

// Owns a vgl_pack. Destroy packs before their context.
class pack
{
public:
    pack() noexcept = default;
    explicit pack(vgl_pack* handle) noexcept : handle_(handle) {}
    pack(const pack&) = delete;
    pack& operator=(const pack&) = delete;
    pack(pack&& other) noexcept : handle_(other.release()) {}
    pack& operator=(pack&& other) noexcept
    {
        if (this != &other)
        {
            reset(other.release());
        }
        return *this;
    }
    ~pack() { reset(); }

    // Adds a pack to a context and starts loading it.
    [[nodiscard]] static expected<pack> create(context& owner,
                                               const vgl_pack_create_info& info) noexcept
    {
        vgl_pack* handle = nullptr;
        const auto r = static_cast<result>(vgl_pack_create(owner.get(), &info, &handle));
        if (failed(r))
        {
            return unexpected(r);
        }
        return pack(handle);
    }

    // Adds the pack at uri with a priority.
    [[nodiscard]] static expected<pack>
    create(context& owner, const char* uri, std::int32_t priority = 0) noexcept
    {
        auto info = init<vgl_pack_create_info>();
        info.uri = uri;
        info.priority = priority;
        return create(owner, info);
    }

    // Adds a terrain generator's pack to a context; see vgl_generator_pack_create.
    [[nodiscard]] static expected<pack>
    create_generated(context& owner, const vgl_generator_pack_create_info& info) noexcept
    {
        vgl_pack* handle = nullptr;
        const auto r = static_cast<result>(vgl_generator_pack_create(owner.get(), &info, &handle));
        if (failed(r))
        {
            return unexpected(r);
        }
        return pack(handle);
    }

    [[nodiscard]] vgl_pack* get() const noexcept { return handle_; }
    [[nodiscard]] explicit operator bool() const noexcept { return handle_ != nullptr; }

    [[nodiscard]] vgl_pack* release() noexcept { return std::exchange(handle_, nullptr); }

    void reset(vgl_pack* handle = nullptr) noexcept
    {
        static_cast<void>(vgl_pack_destroy(std::exchange(handle_, handle)));
    }

    // Changes the priority; see vgl_pack_priority_set.
    [[nodiscard]] result priority_set(std::int32_t priority) noexcept
    {
        return static_cast<result>(vgl_pack_priority_set(handle_, priority));
    }

    [[nodiscard]] expected<std::int32_t> priority_get() const noexcept
    {
        std::int32_t priority = 0;
        const auto r = static_cast<result>(vgl_pack_priority_get(handle_, &priority));
        if (failed(r))
        {
            return unexpected(r);
        }
        return priority;
    }

    // Sets the opacity of an imagery layer, from 0 (hidden) to 1; see vgl_pack_opacity_set.
    [[nodiscard]] result opacity_set(float opacity) noexcept
    {
        return static_cast<result>(vgl_pack_opacity_set(handle_, opacity));
    }

    [[nodiscard]] expected<float> opacity_get() const noexcept
    {
        float opacity = 0.0f;
        const auto r = static_cast<result>(vgl_pack_opacity_get(handle_, &opacity));
        if (failed(r))
        {
            return unexpected(r);
        }
        return opacity;
    }

    [[nodiscard]] expected<pack_status> state_get() const noexcept
    {
        vgl_pack_state state{};
        vgl_result failure = VGL_RESULT_SUCCESS;
        const auto r = static_cast<result>(vgl_pack_state_get(handle_, &state, &failure));
        if (failed(r))
        {
            return unexpected(r);
        }
        return pack_status{static_cast<pack_state>(state), static_cast<result>(failure)};
    }

private:
    vgl_pack* handle_ = nullptr;
};

} // namespace vgl

#endif // VGL_CONTEXT_HPP
