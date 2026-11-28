# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Jeremiah van Oosten

# On Emscripten the tests run on Node.js, the toolchain's emulator. Their main runs on a worker,
# so that it may block while the threads it starts come up, and they read and write the real
# filesystem.
if(EMSCRIPTEN)
    add_link_options("-sPROXY_TO_PTHREAD" "-sPTHREAD_POOL_SIZE=8" "-sEXIT_RUNTIME"
        "-sINITIAL_MEMORY=512MB" "-sNODERAWFS")
endif()

# Test harness: a minimal framework with no dependencies (harness/vgl_test.hpp).
add_library(vgl_test_main STATIC harness/vgl_test_main.cpp)
target_include_directories(vgl_test_main PUBLIC harness)
vgl_target_options(vgl_test_main)

# vgl_add_internal_test(<name> <sources>... [WRITER])
#
# Unit test of internal C++ code. It links the library's object files directly,
# because a shared vgl exports only the C API. WRITER also links the baker's
# pack writers and the Zstandard compressor.
function(vgl_add_internal_test name)
    set(sources ${ARGN})
    list(REMOVE_ITEM sources WRITER)
    add_executable(vgl_test_${name} ${sources})
    target_link_libraries(vgl_test_${name} PRIVATE vgl_objects vgl_test_main)
    if("WRITER" IN_LIST ARGN)
        target_link_libraries(vgl_test_${name} PRIVATE vgl_pack_writer)
        vgl_link_bundled_objects(vgl_test_${name} COMPRESS)
    else()
        vgl_link_bundled_objects(vgl_test_${name})
    endif()
    target_include_directories(vgl_test_${name} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    vgl_target_options(vgl_test_${name})
    add_test(NAME ${name} COMMAND vgl_test_${name})
endfunction()

vgl_add_internal_test(foundation foundation_test.cpp)
vgl_add_internal_test(common common_test.cpp WRITER)
vgl_add_internal_test(geodesy geodesy_test.cpp data/geographiclib_reference.inc)
vgl_add_internal_test(tiling tiling_test.cpp)
vgl_add_internal_test(selection selection_test.cpp)
vgl_add_internal_test(mesh mesh_test.cpp)
vgl_add_internal_test(image image_test.cpp WRITER)
vgl_add_internal_test(pack pack_test.cpp WRITER)
vgl_add_internal_test(context context_test.cpp WRITER)
vgl_add_internal_test(render render_test.cpp WRITER)
# The backends' shared materials code, header-only (backends/common/materials.hpp).
vgl_add_internal_test(materials materials_test.cpp)
target_include_directories(vgl_test_materials PRIVATE "${PROJECT_SOURCE_DIR}")
# And the atmosphere's (backends/common/atmosphere_params.hpp), with vgl_atmosphere_earth_get.
vgl_add_internal_test(atmosphere atmosphere_test.cpp)
target_include_directories(vgl_test_atmosphere PRIVATE "${PROJECT_SOURCE_DIR}")

# Some tests run work on threads of their own, as hosts do.
find_package(Threads REQUIRED)
target_link_libraries(vgl_test_context PRIVATE Threads::Threads)

# The defaults module, compiled into its test rather than linked, so that the test
# can build packs with the library internals in shared builds too.
if(TARGET vgl_defaults)
    vgl_add_internal_test(defaults defaults_test.cpp
        "${PROJECT_SOURCE_DIR}/src/defaults/disk_cache.cpp"
        "${PROJECT_SOURCE_DIR}/src/defaults/file_reader.cpp"
        "${PROJECT_SOURCE_DIR}/src/defaults/files.cpp"
        "${PROJECT_SOURCE_DIR}/src/defaults/thread_pool.cpp"
        "${PROJECT_SOURCE_DIR}/src/defaults/threads.cpp"
        WRITER)
    target_compile_definitions(vgl_test_defaults PRIVATE VGL_DEFAULTS_BUILDING)
    target_include_directories(vgl_test_defaults PRIVATE "${PROJECT_SOURCE_DIR}/src")
    target_link_libraries(vgl_test_defaults PRIVATE Threads::Threads)
endif()

# The HTTP reader, against a small HTTP server in the test on the loopback address.
if(TARGET vgl_defaults AND VGL_DEFAULTS_HTTP AND NOT EMSCRIPTEN)
    get_property(vgl_curl_target GLOBAL PROPERTY VGL_CURL_TARGET)
    # An installed libcurl's imported target is visible only where it was found.
    if(vgl_curl_target STREQUAL "CURL::libcurl")
        find_package(CURL REQUIRED)
    endif()
    vgl_add_internal_test(http http_test.cpp
        "${PROJECT_SOURCE_DIR}/src/defaults/disk_cache.cpp"
        "${PROJECT_SOURCE_DIR}/src/defaults/file_reader.cpp"
        "${PROJECT_SOURCE_DIR}/src/defaults/files.cpp"
        "${PROJECT_SOURCE_DIR}/src/defaults/http_reader.cpp"
        "${PROJECT_SOURCE_DIR}/src/defaults/thread_pool.cpp"
        "${PROJECT_SOURCE_DIR}/src/defaults/threads.cpp"
        WRITER)
    target_compile_definitions(vgl_test_http PRIVATE VGL_DEFAULTS_BUILDING VGL_DEFAULTS_HAS_CURL=1)
    target_include_directories(vgl_test_http PRIVATE "${PROJECT_SOURCE_DIR}/src")
    target_link_libraries(vgl_test_http PRIVATE Threads::Threads ${vgl_curl_target})
    if(WIN32)
        target_link_libraries(vgl_test_http PRIVATE ws2_32)
    endif()
endif()

# Public API smoke tests: the C API header compiles as C99, the C++ wrapper
# compiles as C++, and both link against the library itself.
add_executable(vgl_test_api_c api_c.c)
target_link_libraries(vgl_test_api_c PRIVATE vgl::vgl)
# The OpenGL backend's header is checked too, when the backend is built.
if(TARGET vgl_gl)
    target_link_libraries(vgl_test_api_c PRIVATE vgl::gl)
    target_compile_definitions(vgl_test_api_c PRIVATE VGL_TEST_GL_HEADER)
endif()
set_target_properties(vgl_test_api_c PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON)
vgl_target_options(vgl_test_api_c)
add_test(NAME api_c COMMAND vgl_test_api_c)

add_executable(vgl_test_api_cpp api_cpp.cpp)
target_link_libraries(vgl_test_api_cpp PRIVATE vgl::vgl)
vgl_target_options(vgl_test_api_cpp)
add_test(NAME api_cpp COMMAND vgl_test_api_cpp)

# Baker tests, when the baker (and so GDAL) is built.
if(TARGET vgl_bake)
    add_executable(vgl_test_baker baker_test.cpp)
    target_link_libraries(vgl_test_baker PRIVATE vgl_bake vgl_pack_writer vgl_objects vgl_test_main)
    vgl_link_bundled_objects(vgl_test_baker COMPRESS)
    vgl_target_options(vgl_test_baker)
    add_test(NAME baker COMMAND vgl_test_baker)

    # The check of hosted packs, against a small HTTP server in the test, when the baker has
    # libcurl.
    get_property(vgl_curl_target GLOBAL PROPERTY VGL_CURL_TARGET)
    if(vgl_curl_target)
        add_executable(vgl_test_host_check host_check_test.cpp)
        target_link_libraries(vgl_test_host_check PRIVATE vgl_bake vgl_pack_writer vgl_objects vgl_test_main)
        target_include_directories(vgl_test_host_check PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
        if(WIN32)
            target_link_libraries(vgl_test_host_check PRIVATE ws2_32)
        endif()
        vgl_link_bundled_objects(vgl_test_host_check COMPRESS)
        vgl_target_options(vgl_test_host_check)
        add_test(NAME host_check COMMAND vgl_test_host_check)
    endif()
endif()
