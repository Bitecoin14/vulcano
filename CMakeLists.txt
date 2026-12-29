# SPDX-License-Identifier: LGPL-2.1-or-later
cmake_minimum_required(VERSION 3.25)
project(vulcano VERSION 0.2.0 LANGUAGES CXX)

option(CAD_GUI "Build the prototypes that need Qt" OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

add_library(cad_options INTERFACE)
if(MSVC)
    target_compile_options(cad_options INTERFACE /W4 /permissive- /utf-8 /EHsc)
    target_compile_definitions(cad_options INTERFACE NOMINMAX WIN32_LEAN_AND_MEAN _USE_MATH_DEFINES _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(cad_options INTERFACE -Wall -Wextra)
endif()

find_package(Threads REQUIRED)
find_package(ZLIB REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(Catch2 CONFIG REQUIRED)
find_package(OpenCASCADE CONFIG REQUIRED)

enable_testing()
add_subdirectory(third_party)
add_subdirectory(src)
add_subdirectory(apps)
add_subdirectory(tests)
add_subdirectory(prototypes)
