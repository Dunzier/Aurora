cmake_minimum_required(VERSION 3.25)

project(Aurora VERSION 0.1.0 LANGUAGES CXX)

include(CTest)

option(AURORA_WARNINGS_AS_ERRORS
    "Treat compiler warnings in Aurora's own code as errors" ON)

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
    engine/src/log.cpp
    engine/src/version.cpp
)
add_library(Aurora::aurora ALIAS aurora)

target_include_directories(aurora
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/engine/include>
        $<BUILD_INTERFACE:${PROJECT_BINARY_DIR}/generated>
)

target_link_libraries(aurora PRIVATE aurora_project_options)

add_executable(aurora-viewer viewer/main.cpp)
target_link_libraries(aurora-viewer PRIVATE aurora aurora_project_options)

if(BUILD_TESTING)
    add_executable(aurora_tests
        tests/log_test.cpp
        tests/main.cpp
        tests/mat4_test.cpp
        tests/projection_test.cpp
        tests/quat_test.cpp
        tests/transform_test.cpp
        tests/vec_test.cpp
        tests/version_test.cpp
    )
    target_include_directories(aurora_tests PRIVATE tests)
    target_link_libraries(aurora_tests PRIVATE aurora aurora_project_options)

    add_test(NAME aurora_tests COMMAND aurora_tests)

    add_test(NAME viewer_prints_version
        COMMAND ${CMAKE_COMMAND}
            -DAURORA_VIEWER=$<TARGET_FILE:aurora-viewer>
            -DAURORA_EXPECTED_VERSION=${PROJECT_VERSION}
            -P ${PROJECT_SOURCE_DIR}/tests/check_viewer.cmake
    )
endif()
