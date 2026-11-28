// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeremiah van Oosten
//
// C++ wrapper for vgl/gl.h (docs/c-api.md, section 16). Link vgl::gl.

#ifndef VGL_GL_HPP
#define VGL_GL_HPP

#include <vgl/base.hpp>
#include <vgl/context.hpp>
#include <vgl/gl.h>

#include <cstdint>
#include <span>
#include <utility>

namespace vgl
{

// Owns a vgl_gl_backend. Destroy it on the render thread, with its OpenGL context current and
// before its context.
class gl_backend
{
public:
    gl_backend() noexcept = default;
    explicit gl_backend(vgl_gl_backend* handle) noexcept : handle_(handle) {}
    gl_backend(const gl_backend&) = delete;
    gl_backend& operator=(const gl_backend&) = delete;
    gl_backend(gl_backend&& other) noexcept : handle_(other.release()) {}
    gl_backend& operator=(gl_backend&& other) noexcept
    {
        if (this != &other)
        {
            reset(other.release());
        }
        return *this;
    }
    ~gl_backend() { reset(); }

    // Creates a backend for owner on the current OpenGL context.
    [[nodiscard]] static expected<gl_backend>
    create(context& owner, const vgl_gl_backend_create_info& info) noexcept
    {
        vgl_gl_backend* handle = nullptr;
        const auto r = static_cast<result>(vgl_gl_backend_create(owner.get(), &info, &handle));
        if (failed(r))
        {
            return unexpected(r);
        }
        return gl_backend(handle);
    }

    [[nodiscard]] vgl_gl_backend* get() const noexcept { return handle_; }
    [[nodiscard]] explicit operator bool() const noexcept { return handle_ != nullptr; }

    [[nodiscard]] vgl_gl_backend* release() noexcept { return std::exchange(handle_, nullptr); }

    void reset(vgl_gl_backend* handle = nullptr) noexcept
    {
        static_cast<void>(vgl_gl_backend_destroy(std::exchange(handle_, handle)));
    }

    // Draws the globe into the current framebuffer. info may be null.
    [[nodiscard]] result draw(const vgl_gl_draw_info* info = nullptr) noexcept
    {
        return static_cast<result>(vgl_gl_backend_draw(handle_, info));
    }

    // Sets the stars it draws with VGL_DRAW_FEATURE_STARS (vgl_gl_backend_stars_set).
    [[nodiscard]] result stars_set(std::span<const vgl_star> stars) noexcept
    {
        return static_cast<result>(vgl_gl_backend_stars_set(
            handle_, stars.data(), static_cast<std::uint32_t>(stars.size())));
    }

    // Sets the clouds it draws with VGL_DRAW_FEATURE_CLOUDS (vgl_gl_backend_clouds_set).
    [[nodiscard]] result
    clouds_set(const std::uint8_t* coverage, std::uint32_t width, std::uint32_t height) noexcept
    {
        return static_cast<result>(vgl_gl_backend_clouds_set(handle_, coverage, width, height));
    }

    // Sets the atmosphere it draws with VGL_DRAW_FEATURE_ATMOSPHERE
    // (vgl_gl_backend_atmosphere_set); null selects the Earth's.
    [[nodiscard]] result atmosphere_set(const vgl_atmosphere* atmosphere) noexcept
    {
        return static_cast<result>(vgl_gl_backend_atmosphere_set(handle_, atmosphere));
    }

    // Sets the surface materials that colour terrain without imagery
    // (vgl_gl_backend_materials_set); null removes them.
    [[nodiscard]] result materials_set(const vgl_materials_info* info) noexcept
    {
        return static_cast<result>(vgl_gl_backend_materials_set(handle_, info));
    }

    // Recovers from a lost OpenGL context, on the new one (vgl_gl_backend_device_reset).
    [[nodiscard]] result device_reset() noexcept
    {
        return static_cast<result>(vgl_gl_backend_device_reset(handle_));
    }

private:
    vgl_gl_backend* handle_ = nullptr;
};

} // namespace vgl

#endif // VGL_GL_HPP
