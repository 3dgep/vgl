// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeremiah van Oosten
//
// The controls of the samples that run in a GLFW window (samples/gl/main.cpp lists them): the
// mouse and keys turned into the shared navigation's calls, the debug views' keys, the places on
// 1 to 7, and the keys held for moving, polled each frame. In a browser, also two fingers on a
// touch screen, which pinch, twist and tilt.

#ifndef VGL_SAMPLES_GLFW_CONTROLS_HPP
#define VGL_SAMPLES_GLFW_CONTROLS_HPP

#include "navigation.hpp"
#include "overlay.hpp"
#include "sample_camera.hpp"

#include <array>

struct GLFWwindow;

namespace sample
{

struct glfw_controls
{
    sample::camera* camera = nullptr;
    debug_settings* debug = nullptr;
    overlay* ui = nullptr;
    globe_navigation* nav = nullptr;
    double last_click = -1.0; // When the left button was last pressed, for double-clicks.
    double click_x = 0.0;
    double click_y = 0.0;
    // The two fingers of a touch gesture, by the browser's identifiers, while it lasts.
    bool two_fingers = false;
    std::array<long, 2> finger_ids{};
    // 1 to 7 fly to the Earth's places (sample_check.hpp); off for another planet.
    bool earth_places = true;
    // Walking on the ground: a left drag looks around, and the wheel and the keys that fly the
    // camera do nothing.
    bool walking = false;
    // Called with keys the controls do not use, for the sample's own.
    void (*on_key)(void* user_data, int key) = nullptr;
    void* key_user_data = nullptr;
};

// Points the window's user pointer at the controls and installs its callbacks. Install them
// before Dear ImGui's GLFW backend, which chains to them.
void controls_install(GLFWwindow* window, glfw_controls* controls);

// The movement keys held now, unless the overlay has the keyboard.
navigation_keys controls_keys(GLFWwindow* window, const glfw_controls& controls);

} // namespace sample

#endif // VGL_SAMPLES_GLFW_CONTROLS_HPP
