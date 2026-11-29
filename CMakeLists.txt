cmake_minimum_required(VERSION 3.25)

project(Aurora VERSION 1.0.0 LANGUAGES CXX)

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

# Shaders are compiled to SPIR-V by glslc at build time and embedded as
# generated C++ headers. A missing compiler or a shader error fails the build,
# and the engine never loads shader files at runtime.
find_program(AURORA_GLSLC_EXECUTABLE NAMES glslc
    HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin")
if(NOT AURORA_GLSLC_EXECUTABLE)
    message(FATAL_ERROR
        "glslc was not found. Install the Vulkan SDK (it bundles glslc) or the "
        "distro glslc package, or set VULKAN_SDK so glslc is on the SDK's Bin/"
        "bin directory.")
endif()

set(AURORA_GENERATED_DIR ${PROJECT_BINARY_DIR}/generated)
set(AURORA_SHADER_BUILD_DIR ${PROJECT_BINARY_DIR}/shaders)
set(AURORA_SHADER_INCLUDE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/engine/shaders)
set(AURORA_SHADER_COMMON ${AURORA_SHADER_INCLUDE_DIR}/ibl_common.glsl)
file(MAKE_DIRECTORY ${AURORA_GENERATED_DIR} ${AURORA_SHADER_BUILD_DIR})

function(aurora_embed_shader source stage symbol header_var)
    get_filename_component(stem ${source} NAME_WE)
    set(spv ${AURORA_SHADER_BUILD_DIR}/${stem}_${stage}.spv)
    set(header ${AURORA_GENERATED_DIR}/${stem}_${stage}_spirv.hpp)
    add_custom_command(
        OUTPUT ${header}
        BYPRODUCTS ${spv}
        # SPIR-V 1.5 (the Vulkan 1.2 environment) lowers discard to OpKill
        # instead of requiring the optional DemoteToHelperInvocation feature.
        COMMAND ${AURORA_GLSLC_EXECUTABLE} -fshader-stage=${stage}
                --target-env=vulkan1.2 -O -I${AURORA_SHADER_INCLUDE_DIR} -o ${spv}
                ${CMAKE_CURRENT_SOURCE_DIR}/${source}
        COMMAND ${CMAKE_COMMAND}
                -DINPUT=${spv}
                -DOUTPUT=${header}
                -DSYMBOL=${symbol}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_spirv.cmake
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/${source}
                ${AURORA_SHADER_COMMON}
                ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_spirv.cmake
        COMMENT "Compiling ${stem} shader"
        VERBATIM)
    set(${header_var} ${header} PARENT_SCOPE)
endfunction()

aurora_embed_shader(engine/shaders/scene.vert vert kSceneVertexShader SCENE_VERTEX_HEADER)
aurora_embed_shader(engine/shaders/scene.frag frag kSceneFragmentShader SCENE_FRAGMENT_HEADER)
aurora_embed_shader(engine/shaders/shadow.vert vert kShadowVertexShader SHADOW_VERTEX_HEADER)
aurora_embed_shader(engine/shaders/shadow.frag frag kShadowFragmentShader SHADOW_FRAGMENT_HEADER)
aurora_embed_shader(engine/shaders/tonemap.vert vert kTonemapVertexShader TONEMAP_VERTEX_HEADER)
aurora_embed_shader(engine/shaders/tonemap.frag frag kTonemapFragmentShader TONEMAP_FRAGMENT_HEADER)
aurora_embed_shader(engine/shaders/skybox.vert vert kSkyboxVertexShader SKYBOX_VERTEX_HEADER)
aurora_embed_shader(engine/shaders/skybox.frag frag kSkyboxFragmentShader SKYBOX_FRAGMENT_HEADER)
aurora_embed_shader(engine/shaders/ibl.vert vert kIblVertexShader IBL_VERTEX_HEADER)
aurora_embed_shader(engine/shaders/ibl_equirect.frag frag kIblEquirectFragmentShader
    IBL_EQUIRECT_HEADER)
aurora_embed_shader(engine/shaders/ibl_irradiance.frag frag kIblIrradianceFragmentShader
    IBL_IRRADIANCE_HEADER)
aurora_embed_shader(engine/shaders/ibl_prefilter.frag frag kIblPrefilterFragmentShader
    IBL_PREFILTER_HEADER)
aurora_embed_shader(engine/shaders/ibl_brdf.frag frag kIblBrdfFragmentShader IBL_BRDF_HEADER)
aurora_embed_shader(engine/shaders/bloom.vert vert kBloomVertexShader BLOOM_VERTEX_HEADER)
aurora_embed_shader(engine/shaders/bloom_downsample.frag frag kBloomDownsampleFragmentShader
    BLOOM_DOWNSAMPLE_HEADER)
aurora_embed_shader(engine/shaders/bloom_upsample.frag frag kBloomUpsampleFragmentShader
    BLOOM_UPSAMPLE_HEADER)
add_custom_target(aurora_shaders DEPENDS ${SCENE_VERTEX_HEADER} ${SCENE_FRAGMENT_HEADER}
    ${SHADOW_VERTEX_HEADER} ${SHADOW_FRAGMENT_HEADER}
    ${TONEMAP_VERTEX_HEADER} ${TONEMAP_FRAGMENT_HEADER}
    ${SKYBOX_VERTEX_HEADER} ${SKYBOX_FRAGMENT_HEADER}
    ${IBL_VERTEX_HEADER} ${IBL_EQUIRECT_HEADER} ${IBL_IRRADIANCE_HEADER}
    ${IBL_PREFILTER_HEADER} ${IBL_BRDF_HEADER}
    ${BLOOM_VERTEX_HEADER} ${BLOOM_DOWNSAMPLE_HEADER} ${BLOOM_UPSAMPLE_HEADER})

# The asset importer is an internal library so the headless tests can drive the
# parsers and decoders directly with fixture bytes. It contains no Vulkan and
# is not part of the public API.
add_library(aurora_asset STATIC
    engine/src/asset/gltf.cpp
    engine/src/asset/hdr.cpp
    engine/src/asset/inflate.cpp
    engine/src/asset/jpeg.cpp
    engine/src/asset/json.cpp
    engine/src/asset/loader.cpp
    engine/src/asset/png.cpp
)
target_include_directories(aurora_asset PRIVATE
    ${PROJECT_SOURCE_DIR}/engine/include
    ${PROJECT_SOURCE_DIR}/engine/src)
target_link_libraries(aurora_asset PRIVATE aurora_project_options)

add_library(aurora STATIC
    engine/src/bloom.cpp
    engine/src/engine.cpp
    engine/src/frame_graph.cpp
    engine/src/gpu_timing.cpp
    engine/src/ibl.cpp
    engine/src/log.cpp
    engine/src/scene_lights.cpp
    engine/src/scene_store.cpp
    engine/src/cascade.cpp
    engine/src/skybox.cpp
    engine/src/tonemap.cpp
    engine/src/version.cpp
    engine/src/vulkan_engine.cpp
    engine/src/vulkan_scene.cpp
    engine/src/vulkan_surface.cpp
    engine/src/vulkan_swapchain.cpp
    engine/src/window.cpp
)

target_link_libraries(aurora PRIVATE Vulkan::Vulkan aurora_asset)
add_library(Aurora::aurora ALIAS aurora)

if(MSVC)
    # Delay-load the Vulkan loader so a missing vulkan-1.dll becomes a
    # descriptive initialize error instead of a process-start failure. The
    # engine probes the loader first; delayimp supplies the helper.
    target_link_options(aurora INTERFACE "/DELAYLOAD:vulkan-1.dll")
    target_link_libraries(aurora INTERFACE delayimp)
endif()

target_include_directories(aurora
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/engine/include>
        $<BUILD_INTERFACE:${PROJECT_BINARY_DIR}/generated>
    PRIVATE
        ${PROJECT_SOURCE_DIR}/engine/src
        ${AURORA_GENERATED_DIR}
)
add_dependencies(aurora aurora_shaders)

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
add_library(aurora_viewer_app STATIC viewer/app.cpp viewer/options.cpp)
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
        tests/frame_failure_test.cpp
        tests/frame_graph_test.cpp
        tests/gltf_test.cpp
        tests/gpu_timing_test.cpp
        tests/half_test.cpp
        tests/hdr_test.cpp
        tests/jpeg_test.cpp
        tests/json_test.cpp
        tests/log_test.cpp
        tests/main.cpp
        tests/mat4_test.cpp
        tests/png_test.cpp
        tests/projection_test.cpp
        tests/public_headers_test.cpp
        tests/quat_test.cpp
        tests/scene_lights_test.cpp
        tests/scene_test.cpp
        tests/cascade_test.cpp
        tests/smoke_app_test.cpp
        tests/transform_test.cpp
        tests/vec_test.cpp
        tests/version_test.cpp
        tests/viewer_app_test.cpp
        tests/vulkan_common_test.cpp
        tests/window_test.cpp
    )
    target_include_directories(aurora_tests PRIVATE tests ${PROJECT_SOURCE_DIR}/engine/src)
    target_compile_definitions(aurora_tests PRIVATE
        AURORA_TEST_FIXTURES_DIR="${PROJECT_SOURCE_DIR}/tests/fixtures"
        AURORA_ASSETS_DIR="${PROJECT_SOURCE_DIR}/assets")
    target_link_libraries(aurora_tests PRIVATE aurora aurora_asset aurora_viewer_app
        aurora_smoke_app aurora_project_options Vulkan::Vulkan)

    if(WIN32 AND AURORA_WINDOW_TESTS)
        target_sources(aurora_tests PRIVATE tests/win32_window_test.cpp tests/engine_window_test.cpp)
        target_link_libraries(aurora_tests PRIVATE user32)

        add_test(NAME viewer_loader_acceptance
            COMMAND powershell -NoProfile -ExecutionPolicy Bypass
                -File ${PROJECT_SOURCE_DIR}/tests/check_viewer_loader.ps1
                -Viewer $<TARGET_FILE:aurora-viewer>
        )
        add_test(NAME viewer_window_acceptance
            COMMAND powershell -NoProfile -ExecutionPolicy Bypass
                -File ${PROJECT_SOURCE_DIR}/tests/check_viewer_window.ps1
                -Viewer $<TARGET_FILE:aurora-viewer>
                -ExpectedVersion ${PROJECT_VERSION}
                -Scene ${PROJECT_SOURCE_DIR}/assets/fixtures/solid.glb
                -Mode solid
        )
        add_test(NAME viewer_window_lit_shadow_acceptance
            COMMAND powershell -NoProfile -ExecutionPolicy Bypass
                -File ${PROJECT_SOURCE_DIR}/tests/check_viewer_window.ps1
                -Viewer $<TARGET_FILE:aurora-viewer>
                -ExpectedVersion ${PROJECT_VERSION}
                -Scene ${PROJECT_SOURCE_DIR}/assets/fixtures/lit-shadow.glb
                -Mode lit-shadow
        )
        add_test(NAME viewer_window_ibl_acceptance
            COMMAND powershell -NoProfile -ExecutionPolicy Bypass
                -File ${PROJECT_SOURCE_DIR}/tests/check_viewer_window.ps1
                -Viewer $<TARGET_FILE:aurora-viewer>
                -ExpectedVersion ${PROJECT_VERSION}
                -Scene ${PROJECT_SOURCE_DIR}/assets/fixtures/ibl.glb
                -Mode ibl
                -Environment ${PROJECT_SOURCE_DIR}/assets/fixtures/ibl-sky.hdr
        )
        add_test(NAME viewer_window_showcase_acceptance
            COMMAND powershell -NoProfile -ExecutionPolicy Bypass
                -File ${PROJECT_SOURCE_DIR}/tests/check_viewer_window.ps1
                -Viewer $<TARGET_FILE:aurora-viewer>
                -ExpectedVersion ${PROJECT_VERSION}
                -Mode showcase
                -WorkingDirectory ${PROJECT_SOURCE_DIR}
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
                ${PROJECT_SOURCE_DIR}/assets/fixtures/solid.glb
        )
        add_test(NAME viewer_window_lit_shadow_acceptance
            COMMAND bash ${PROJECT_SOURCE_DIR}/tests/check_viewer_window_x11.sh
                $<TARGET_FILE:aurora-viewer>
                $<TARGET_FILE:aurora_x11_window_driver>
                ${PROJECT_VERSION}
                ${PROJECT_SOURCE_DIR}/assets/fixtures/lit-shadow.glb
                lit-shadow
        )
        add_test(NAME viewer_window_ibl_acceptance
            COMMAND bash ${PROJECT_SOURCE_DIR}/tests/check_viewer_window_x11.sh
                $<TARGET_FILE:aurora-viewer>
                $<TARGET_FILE:aurora_x11_window_driver>
                ${PROJECT_VERSION}
                ${PROJECT_SOURCE_DIR}/assets/fixtures/ibl.glb
                ibl
                ${PROJECT_SOURCE_DIR}/assets/fixtures/ibl-sky.hdr
        )
        # The showcase kind launches the Viewer with no arguments, so it loads
        # the bundled assets relative to the repository root; the scene path is
        # passed only to keep the positional arguments uniform.
        add_test(NAME viewer_window_showcase_acceptance
            COMMAND bash ${PROJECT_SOURCE_DIR}/tests/check_viewer_window_x11.sh
                $<TARGET_FILE:aurora-viewer>
                $<TARGET_FILE:aurora_x11_window_driver>
                ${PROJECT_VERSION}
                ${PROJECT_SOURCE_DIR}/assets/showcase/ibl-showcase.glb
                showcase
        )
    endif()

    if(AURORA_WINDOW_TESTS)
        # The smoke run drives its own window to completion and reports through
        # its exit code; fail it on any validation output from either stream.
        add_test(NAME smoke_run COMMAND $<TARGET_FILE:aurora-smoke>)
        set_tests_properties(smoke_run PROPERTIES
            WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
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
