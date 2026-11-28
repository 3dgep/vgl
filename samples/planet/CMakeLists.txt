# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Jeremiah van Oosten

# Procedural planet sample (design document, section 7.7): terrain from a generator, drawn by
# the OpenGL backend in a GLFW window, from orbit down to walking on the ground. With --check,
# it is also the test of terrain generators on a planet other than the Earth.

if(NOT TARGET vgl_imgui_glfw_gl3 OR EMSCRIPTEN)
    return()
endif()

add_executable(vgl_planet_sample main.cpp surface.cpp surface.hpp terrain.cpp terrain.hpp)
set_target_properties(vgl_planet_sample PROPERTIES
    OUTPUT_NAME vgl-planet ARCHIVE_OUTPUT_NAME vgl-planet-sample)
target_link_libraries(vgl_planet_sample PRIVATE
    vgl_sample_glfw vgl_sample_common vgl_sample_overlay vgl::vgl vgl::defaults vgl::gl glfw vgl_imgui_glfw_gl3)
vgl_target_options(vgl_planet_sample)

if(VGL_BUILD_TESTS AND VGL_TEST_GL)
    add_test(NAME planet COMMAND vgl_planet_sample --check)
    add_test(NAME planet_refine COMMAND vgl_planet_sample --check --refine)
endif()
