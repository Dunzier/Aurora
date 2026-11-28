cmake_minimum_required(VERSION 3.25)

project(Aurora VERSION 0.1.0 LANGUAGES CXX)

include(CTest)

find_package(Threads REQUIRED)
find_package(Vulkan REQUIRED)

option(AURORA_WARNINGS_AS_ERRORS
    "Treat compiler warnings in Aurora's own code as errors" ON)

# Real-window tests need a desktop. CI leaves them off; developers opt in.
option(AURORA_WINDOW_TESTS
    "Build tests that open a real platform window (requires a desktop)" OFF)

# Shared warning and language settings for targets owned by this repository.
# Applied PRIVATE so consumers of the Aurora library do not inherit them.
add_library(aurora_project_options INTERFACE)
target_compile_features(aurora_project_options INTERFACE cxx_std_20)

if(MSVC)
    target_compile_options(aurora_project_options INTERFACE
        /W4
        /permissive-
        /utf-8
    )
    if(AURORA_WARNINGS_AS_ERRORS)
        target_compile_options(aurora_project_options INTERFACE /WX)
    endif()
else()
    target_compile_options(aurora_project_options INTERFACE
        -Wall
        -Wextra
        -Wpedantic
    )
    if(AURORA_WARNINGS_AS_ERRORS)
        target_compile_options(aurora_project_options INTERFACE -Werror)
    endif()
endif()

# The version header is generated from the CMake project version so there is
# one source of truth for release numbers.
configure_file(
    engine/include/aurora/version.hpp.in
    ${PROJECT_BINARY_DIR}/generated/aurora/version.hpp
    @ONLY
)

add_library(aurora STATIC
    engine/src/engine.cpp
    engine/src/log.cpp
    engine/src/version.cpp
    engine/src/vulkan_engine.cpp
    engine/src/vulkan_surface.cpp
    engine/src/vulkan_swapchain.cpp
    engine/src/window.cpp
)

target_link_libraries(aurora PRIVATE Vulkan::Vulkan)
add_library(Aurora::aurora ALIAS aurora)

target_include_directories(aurora
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/engine/include>
        $<BUILD_INTERFACE:${PROJECT_BINARY_DIR}/generated>
    PRIVATE
        ${PROJECT_SOURCE_DIR}/engine/src
)

# The window helper dispatches to a hand-written platform backend at build time.
if(WIN32)
    target_sources(aurora PRIVATE platform/win32/window.cpp)
    target_compile_definitions(aurora PRIVATE UNICODE _UNICODE)
    target_link_libraries(aurora PRIVATE user32)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(X11 REQUIRED)
    target_sources(aurora PRIVATE platform/x11/window.cpp)
    target_link_libraries(aurora PRIVATE X11::X11)
endif()

target_link_libraries(aurora PRIVATE aurora_project_options)

# The Viewer's event loop lives in its own target so tests can drive it with a
# fake window.
add_library(aurora_viewer_app STATIC viewer/app.cpp)
target_include_directories(aurora_viewer_app PUBLIC ${PROJECT_SOURCE_DIR}/viewer)
target_link_libraries(aurora_viewer_app PUBLIC aurora PRIVATE aurora_project_options Threads::Threads)

add_executable(aurora-viewer viewer/main.cpp)
target_link_libraries(aurora-viewer PRIVATE aurora_viewer_app aurora_project_options)

# The smoke run is a non-interactive acceptance executable. Its sequence lives
# in a library so the unit tests can drive it with a fake window and engine.
add_library(aurora_smoke_app STATIC smoke/smoke_app.cpp)
target_include_directories(aurora_smoke_app PUBLIC ${PROJECT_SOURCE_DIR}/smoke)
target_link_libraries(aurora_smoke_app PUBLIC aurora PRIVATE aurora_project_options Threads::Threads)

add_executable(aurora-smoke smoke/main.cpp)
target_link_libraries(aurora-smoke PRIVATE aurora_smoke_app aurora_project_options)

if(BUILD_TESTING)
    add_executable(aurora_tests
        tests/engine_test.cpp
        tests/log_test.cpp
        tests/main.cpp
        tests/mat4_test.cpp
        tests/projection_test.cpp
        tests/public_headers_test.cpp
        tests/quat_test.cpp
        tests/smoke_app_test.cpp
        tests/transform_test.cpp
        tests/vec_test.cpp
        tests/version_test.cpp
        tests/viewer_app_test.cpp
        tests/window_test.cpp
    )
    target_include_directories(aurora_tests PRIVATE tests)
    target_link_libraries(aurora_tests PRIVATE aurora aurora_viewer_app aurora_smoke_app
        aurora_project_options)

    if(WIN32 AND AURORA_WINDOW_TESTS)
        target_sources(aurora_tests PRIVATE tests/win32_window_test.cpp tests/engine_window_test.cpp)
        target_link_libraries(aurora_tests PRIVATE user32)

        add_test(NAME viewer_window_acceptance
            COMMAND powershell -NoProfile -ExecutionPolicy Bypass
                -File ${PROJECT_SOURCE_DIR}/tests/check_viewer_window.ps1
                -Viewer $<TARGET_FILE:aurora-viewer>
                -ExpectedVersion ${PROJECT_VERSION}
        )
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND AURORA_WINDOW_TESTS)
        target_sources(aurora_tests PRIVATE tests/x11_window_test.cpp tests/x11_engine_window_test.cpp)
        target_link_libraries(aurora_tests PRIVATE X11::X11)

        add_executable(aurora_x11_window_driver tests/x11_window_driver.cpp)
        target_link_libraries(aurora_x11_window_driver PRIVATE X11::X11 aurora_project_options)

        add_test(NAME viewer_window_acceptance
            COMMAND bash ${PROJECT_SOURCE_DIR}/tests/check_viewer_window_x11.sh
                $<TARGET_FILE:aurora-viewer>
                $<TARGET_FILE:aurora_x11_window_driver>
                ${PROJECT_VERSION}
        )
    endif()

    if(AURORA_WINDOW_TESTS)
        # The smoke run drives its own window to completion and reports through
        # its exit code; fail it on any validation output from either stream.
        add_test(NAME smoke_run COMMAND $<TARGET_FILE:aurora-smoke>)
        set_tests_properties(smoke_run PROPERTIES
            FAIL_REGULAR_EXPRESSION "Validation Error;VUID-")
    endif()

    add_test(NAME aurora_tests COMMAND aurora_tests)

    # Real-window tests run with the validation layer in debug builds. Fail the
    # test if the layer reported anything, whichever stream it printed to.
    set_tests_properties(aurora_tests PROPERTIES
        FAIL_REGULAR_EXPRESSION "Validation Error;VUID-")

    add_test(NAME viewer_prints_version
        COMMAND ${CMAKE_COMMAND}
            -DAURORA_VIEWER=$<TARGET_FILE:aurora-viewer>
            -DAURORA_EXPECTED_VERSION=${PROJECT_VERSION}
            -P ${PROJECT_SOURCE_DIR}/tests/check_viewer.cmake
    )
endif()
