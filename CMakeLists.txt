cmake_minimum_required(VERSION 3.21)

project(Atlas LANGUAGES C CXX)

option(ATLAS_UPDATE_SUBMODULES "Synchronize and initialize Atlas submodules during configuration" OFF)

if (ATLAS_UPDATE_SUBMODULES)
    find_package(Git REQUIRED)
    execute_process(
            COMMAND ${GIT_EXECUTABLE} submodule sync --recursive
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
            COMMAND_ERROR_IS_FATAL ANY
    )
    execute_process(
            COMMAND ${GIT_EXECUTABLE} submodule update --init --recursive
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
            COMMAND_ERROR_IS_FATAL ANY
    )
endif ()


set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

set(JOLT_VERSION "5.6.0")

message(STATUS "Using Compiler: ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
message(STATUS "Compiler at path:" ${CMAKE_CXX_COMPILER})

set(ATLAS_BUILD_REVISION "unknown")
find_package(Git QUIET)
if (GIT_FOUND)
    execute_process(
            COMMAND ${GIT_EXECUTABLE} rev-parse HEAD
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
            OUTPUT_VARIABLE ATLAS_GIT_REVISION
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET
            RESULT_VARIABLE ATLAS_GIT_RESULT
    )
    if (ATLAS_GIT_RESULT EQUAL 0 AND ATLAS_GIT_REVISION MATCHES "^[0-9a-f]+$")
        set(ATLAS_BUILD_REVISION "${ATLAS_GIT_REVISION}")
    endif ()
endif ()

add_compile_definitions(
        ATLAS_VERSION="Beta 4 Gaia"
        ATLAS_BUILD_REVISION="${ATLAS_BUILD_REVISION}"
)
if (WIN32)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
endif ()

set(CMAKE_INTERPROCEDURAL_OPTIMIZATION OFF)

# ─── Compiler Diagnostics ────────────────────────────────────────────────────
if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_compile_options(-fdiagnostics-color=always)
elseif (CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_compile_options(-fcolor-diagnostics)
endif ()
add_library(atlas_warnings INTERFACE)

if (MSVC)
    target_compile_options(atlas_warnings INTERFACE
            /W4
            /WX
            /permissive-
    )
else ()
    target_compile_options(atlas_warnings INTERFACE
            -Wall
            -Wextra
            -Wpedantic
            -Werror
            -Wno-gnu-anonymous-struct
    )
endif ()

# ─── Build Type ──────────────────────────────────────────────────────────────
message(STATUS "Building for platform: ${CMAKE_SYSTEM_NAME}")
if (NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug)
endif ()

# ─── Output Directories ──────────────────────────────────────────────────────
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

# ─── Rendering Backend ───────────────────────────────────────────────────────
set(BACKEND "AUTO" CACHE STRING "Rendering backend: AUTO, VULKAN, METAL")
set_property(CACHE BACKEND PROPERTY STRINGS AUTO VULKAN METAL)
string(TOUPPER "${BACKEND}" BACKEND)

if (BACKEND STREQUAL "AUTO")
    if (APPLE)
        set(BACKEND "METAL")
    else ()
        set(BACKEND "VULKAN")
    endif ()
endif ()

set(BACKEND_VULKAN OFF)
set(BACKEND_METAL OFF)

if (BACKEND STREQUAL "VULKAN")
    set(BACKEND_VULKAN ON)
elseif (BACKEND STREQUAL "METAL")
    set(BACKEND_METAL ON)
else ()
    message(FATAL_ERROR "Invalid BACKEND='${BACKEND}'. Valid values are: AUTO, VULKAN, METAL")
endif ()

message(STATUS "Selected backend: ${BACKEND}")

# ─── Options ─────────────────────────────────────────────────────────────────
option(ATLAS_BUILD_EDITOR "Build the Qt editor" ON)
option(ATLAS_BUILD_RUNTIME "Build the scripting runtime and project runner" ON)
option(ATLAS_BUILD_TESTS "Build standalone native C++ tests" ON)
if (ATLAS_BUILD_EDITOR AND NOT ATLAS_BUILD_RUNTIME)
    message(FATAL_ERROR "ATLAS_BUILD_EDITOR requires ATLAS_BUILD_RUNTIME")
endif ()

option(BEZEL_NATIVE "Enable Bezel Native" OFF)
option(ENABLE_FTET_WILD "Enable fTetWild softbody tetrahedralization" ON)
if (WIN32)
    set(ENABLE_FTET_WILD OFF CACHE BOOL "Enable fTetWild softbody tetrahedralization" FORCE)
endif ()

# Force static third-party builds where possible.
set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build dependencies as static libraries" FORCE)

# ─── FetchContent ────────────────────────────────────────────────────────────
include(FetchContent)
foreach (ATLAS_CMAKE_POLICY IN ITEMS CMP0135 CMP0169)
    if (POLICY ${ATLAS_CMAKE_POLICY})
        cmake_policy(SET ${ATLAS_CMAKE_POLICY} NEW)
    endif ()
endforeach ()

# Doxygen CSS
FetchContent_Declare(
        doxygen-awesome-css
        URL https://github.com/jothepro/doxygen-awesome-css/archive/refs/tags/v2.4.0.zip
)
FetchContent_MakeAvailable(doxygen-awesome-css)
FetchContent_GetProperties(doxygen-awesome-css SOURCE_DIR AWESOME_CSS_DIR)

# glm (header-only)
FetchContent_Declare(
        glm
        GIT_REPOSITORY https://github.com/g-truc/glm.git
        GIT_TAG 1.0.1
        GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(glm)

# fmt
FetchContent_Declare(
        fmt
        GIT_REPOSITORY https://github.com/fmtlib/fmt.git
        GIT_TAG 12.1.0
        GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(fmt)

# SDL3
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
        SDL3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG release-3.2.10
        GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(SDL3)

# Freetype
if (WIN32)
    set(FT_DISABLE_ZLIB ON CACHE BOOL "" FORCE)
else ()
    set(FT_DISABLE_ZLIB OFF CACHE BOOL "" FORCE)
endif ()
set(FT_DISABLE_BZIP2 ON CACHE BOOL "" FORCE)
set(FT_DISABLE_PNG ON CACHE BOOL "" FORCE)
set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BROTLI ON CACHE BOOL "" FORCE)

FetchContent_Declare(
        freetype
        GIT_REPOSITORY https://github.com/freetype/freetype.git
        GIT_TAG VER-2-13-3
        GIT_SHALLOW TRUE
)

FetchContent_GetProperties(freetype)
if (NOT freetype_POPULATED)
    FetchContent_MakeAvailable(freetype)
endif ()

# Assimp
set(ASSIMP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_ASSIMP_TOOLS OFF CACHE BOOL "" FORCE)
set(ASSIMP_INSTALL OFF CACHE BOOL "" FORCE)
set(ASSIMP_INJECT_DEBUG_POSTFIX OFF CACHE BOOL "" FORCE)
set(ASSIMP_WARNINGS_AS_ERRORS OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_USD_IMPORTER ON CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_GLTF_IMPORTER ON CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_ZLIB ON CACHE BOOL "" FORCE)
FetchContent_Declare(
        assimp
        GIT_REPOSITORY https://github.com/assimp/assimp.git
        GIT_TAG v6.0.2
        GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(assimp)

if (APPLE AND TARGET zlibstatic AND CMAKE_C_COMPILER_ID MATCHES "Clang")
    target_compile_options(zlibstatic PRIVATE -UTARGET_OS_MAC)
endif ()

set(ASSIMP_POLY2TRI_SHAPES
        "${assimp_SOURCE_DIR}/contrib/poly2tri/poly2tri/common/shapes.h"
)
if (EXISTS "${ASSIMP_POLY2TRI_SHAPES}")
    file(READ "${ASSIMP_POLY2TRI_SHAPES}" ASSIMP_POLY2TRI_SHAPES_CONTENT)
    if (NOT ASSIMP_POLY2TRI_SHAPES_CONTENT MATCHES "#include <ostream>")
        string(
                REPLACE
                "#include <stdexcept>"
                "#include <ostream>\n#include <stdexcept>"
                ASSIMP_POLY2TRI_SHAPES_CONTENT
                "${ASSIMP_POLY2TRI_SHAPES_CONTENT}"
        )
        file(WRITE "${ASSIMP_POLY2TRI_SHAPES}"
                "${ASSIMP_POLY2TRI_SHAPES_CONTENT}")
    endif ()
endif ()

set(TINYUSDZ_IO_HEADER
        "${assimp_SOURCE_DIR}/contrib/tinyusdz/autoclone/tinyusdz_repo-src/src/io-util.hh"
)
if (EXISTS "${TINYUSDZ_IO_HEADER}")
    file(READ "${TINYUSDZ_IO_HEADER}" TINYUSDZ_IO_CONTENT)
    string(REPLACE "#if defined(WIN32)" "#if defined(_WIN32)"
            TINYUSDZ_IO_PATCHED "${TINYUSDZ_IO_CONTENT}")
    if (NOT TINYUSDZ_IO_PATCHED STREQUAL TINYUSDZ_IO_CONTENT)
        file(WRITE "${TINYUSDZ_IO_HEADER}" "${TINYUSDZ_IO_PATCHED}")
    endif ()
endif ()

set(TINYUSDZ_VALUE_TYPES
        "${assimp_SOURCE_DIR}/contrib/tinyusdz/autoclone/tinyusdz_repo-src/src/value-types.hh"
)

if (EXISTS "${TINYUSDZ_VALUE_TYPES}")
    file(READ "${TINYUSDZ_VALUE_TYPES}" TINYUSDZ_VALUE_TYPES_CONTENT)

    if (NOT TINYUSDZ_VALUE_TYPES_CONTENT MATCHES "#include <cstdint>")
        string(
                REPLACE
                "#pragma once"
                "#pragma once\n#include <cstdint>"
                TINYUSDZ_VALUE_TYPES_CONTENT
                "${TINYUSDZ_VALUE_TYPES_CONTENT}"
        )

        file(
                WRITE
                "${TINYUSDZ_VALUE_TYPES}"
                "${TINYUSDZ_VALUE_TYPES_CONTENT}"
        )

        message(STATUS "Patched tinyusdz value-types.hh with <cstdint>")
    endif ()
endif ()

set(TINYUSDZ_RENDER_DATA
        "${assimp_SOURCE_DIR}/contrib/tinyusdz/autoclone/tinyusdz_repo-src/src/tydra/render-data.cc"
)
if (EXISTS "${TINYUSDZ_RENDER_DATA}")
    file(READ "${TINYUSDZ_RENDER_DATA}" TINYUSDZ_RENDER_DATA_CONTENT)
    if (NOT TINYUSDZ_RENDER_DATA_CONTENT MATCHES "#include <iterator>")
        string(
                REPLACE
                "#include <numeric>"
                "#include <iterator>\n#include <numeric>"
                TINYUSDZ_RENDER_DATA_CONTENT
                "${TINYUSDZ_RENDER_DATA_CONTENT}"
        )
        file(WRITE "${TINYUSDZ_RENDER_DATA}"
                "${TINYUSDZ_RENDER_DATA_CONTENT}")
    endif ()
endif ()

set(TINYUSDZ_VALUE_PPRINT
        "${assimp_SOURCE_DIR}/contrib/tinyusdz/autoclone/tinyusdz_repo-src/src/value-pprint.cc"
)
if (EXISTS "${TINYUSDZ_VALUE_PPRINT}")
    file(READ "${TINYUSDZ_VALUE_PPRINT}" TINYUSDZ_VALUE_PPRINT_CONTENT)
    if (NOT TINYUSDZ_VALUE_PPRINT_CONTENT MATCHES "#include <iterator>")
        string(
                REPLACE
                "#include <sstream>"
                "#include <iterator>\n#include <sstream>"
                TINYUSDZ_VALUE_PPRINT_CONTENT
                "${TINYUSDZ_VALUE_PPRINT_CONTENT}"
        )
        file(WRITE "${TINYUSDZ_VALUE_PPRINT}"
                "${TINYUSDZ_VALUE_PPRINT_CONTENT}")
    endif ()
endif ()

if (UNIX AND NOT APPLE)
    target_include_directories(assimp PRIVATE /usr/include/minizip)
endif ()

# OpenAL Soft
set(ALSOFT_UTILS OFF CACHE BOOL "" FORCE)
set(ALSOFT_EXAMPLES OFF CACHE BOOL "" FORCE)
set(ALSOFT_TESTS OFF CACHE BOOL "" FORCE)
set(ALSOFT_INSTALL_CONFIG OFF CACHE BOOL "" FORCE)
set(ALSOFT_INSTALL OFF CACHE BOOL "" FORCE)
set(ALSOFT_ENABLE_MODULES OFF CACHE BOOL "" FORCE)
set(LIBTYPE STATIC CACHE STRING "" FORCE)
FetchContent_Declare(
        openal_soft
        GIT_REPOSITORY https://github.com/kcat/openal-soft.git
        GIT_TAG 1.25.2
        GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(openal_soft)

file(GLOB OPENAL_EFFECT_SOURCES "${openal_soft_SOURCE_DIR}/alc/effects/*.cpp")
foreach (OPENAL_EFFECT_SOURCE IN LISTS OPENAL_EFFECT_SOURCES)
    file(READ "${OPENAL_EFFECT_SOURCE}" OPENAL_EFFECT_CONTENT)
    set(OPENAL_EFFECT_ORIGINAL "${OPENAL_EFFECT_CONTENT}")
    string(REPLACE
            "auto &upsampler = mUpsampler.emplace();"
            "using upsampler_t = decltype(mUpsampler)::value_type;\n        auto &upsampler = mUpsampler.emplace(upsampler_t{});"
            OPENAL_EFFECT_CONTENT
            "${OPENAL_EFFECT_CONTENT}"
    )
    string(REPLACE
            "std::ranges::for_each(mAmbiSplitter | std::views::join, &BandSplitter::clear);"
            "std::ranges::for_each(mAmbiSplitter | std::views::join, [](BandSplitter &splitter) { splitter.clear(); });"
            OPENAL_EFFECT_CONTENT
            "${OPENAL_EFFECT_CONTENT}"
    )
    if (NOT OPENAL_EFFECT_CONTENT STREQUAL OPENAL_EFFECT_ORIGINAL)
        file(WRITE "${OPENAL_EFFECT_SOURCE}" "${OPENAL_EFFECT_CONTENT}")
    endif ()
endforeach ()

set(OPENAL_ALC_SOURCE "${openal_soft_SOURCE_DIR}/alc/alc.cpp")
if (EXISTS "${OPENAL_ALC_SOURCE}")
    file(READ "${OPENAL_ALC_SOURCE}" OPENAL_ALC_CONTENT)
    set(OPENAL_ALC_ORIGINAL "${OPENAL_ALC_CONTENT}")
    string(REPLACE
            "std::views::transform(&ContextBase::EffectSlotCluster::operator*)"
            "std::views::transform([](ContextBase::EffectSlotCluster &cluster) -> auto& { return *cluster; })"
            OPENAL_ALC_CONTENT
            "${OPENAL_ALC_CONTENT}"
    )
    if (NOT OPENAL_ALC_CONTENT STREQUAL OPENAL_ALC_ORIGINAL)
        file(WRITE "${OPENAL_ALC_SOURCE}" "${OPENAL_ALC_CONTENT}")
    endif ()
endif ()

if (TARGET OpenAL AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(OpenAL PRIVATE
            $<$<COMPILE_LANGUAGE:CXX>:-Wno-error=function-effects>
    )
    if (APPLE)
        target_compile_options(OpenAL PRIVATE
                $<$<COMPILE_LANGUAGE:CXX>:-Wno-elaborated-enum-base>
                $<$<COMPILE_LANGUAGE:CXX>:-Wno-undef>
        )
    endif ()
endif ()

# Jolt
if (NOT BEZEL_NATIVE)
    set(TARGET_SAMPLES OFF CACHE BOOL "" FORCE)
    set(TARGET_HELLO_WORLD OFF CACHE BOOL "" FORCE)
    set(TARGET_VIEWER OFF CACHE BOOL "" FORCE)
    set(TARGET_UNIT_TESTS OFF CACHE BOOL "" FORCE)
    set(TARGET_PERFORMANCE_TEST OFF CACHE BOOL "" FORCE)

    set(JPH_USE_DX12 OFF CACHE BOOL "" FORCE)
    set(JPH_USE_VK OFF CACHE BOOL "" FORCE)
    set(JPH_USE_MTL OFF CACHE BOOL "" FORCE)
    set(JPH_USE_CPU_COMPUTE OFF CACHE BOOL "" FORCE)

    FetchContent_Declare(
            JoltPhysics
            GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
            GIT_TAG v${JOLT_VERSION}
            GIT_SHALLOW TRUE
            SOURCE_SUBDIR Build
    )

    set(JPH_DEBUG_RENDERER ON CACHE BOOL "" FORCE)
    set(JPH_PROFILE_ENABLED ON CACHE BOOL "" FORCE)
    set(JPH_OBJECT_STREAM ON CACHE BOOL "" FORCE)
    set(JPH_ENABLE_IPO OFF CACHE BOOL "" FORCE)
    set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
    if (WIN32)
        foreach (ATLAS_JOLT_CPU_FEATURE SSE4_1 SSE4_2 AVX AVX2 AVX512 LZCNT TZCNT F16C FMADD)
            set(USE_${ATLAS_JOLT_CPU_FEATURE} OFF CACHE BOOL "" FORCE)
        endforeach ()
    endif ()

    set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "Disable Jolt LTO" FORCE)

    FetchContent_MakeAvailable(JoltPhysics)

    if (TARGET Jolt)
        set_target_properties(
                Jolt
                PROPERTIES INTERPROCEDURAL_OPTIMIZATION OFF
        )
    endif ()

    message(STATUS "Downloaded Jolt Physics, version ${JOLT_VERSION}")
endif ()
if (NOT BEZEL_NATIVE AND ENABLE_FTET_WILD)
    include(cmake/AtlasTetrahedralization.cmake)
endif ()

# ─── FetchContent include roots ──────────────────────────────────────────────
set(ATLAS_DEP_INCLUDE_DIRS
        ${glm_SOURCE_DIR}
        ${SDL3_SOURCE_DIR}/include
        ${freetype_SOURCE_DIR}/include
        ${assimp_SOURCE_DIR}/include
        ${openal_soft_SOURCE_DIR}/include
)

if (NOT BEZEL_NATIVE)
    list(APPEND ATLAS_DEP_INCLUDE_DIRS ${joltphysics_SOURCE_DIR})
endif ()

# ─── Backend Definitions ─────────────────────────────────────────────────────
if (BACKEND_VULKAN)
    add_compile_definitions(VULKAN GLM_FORCE_DEPTH_ZERO_TO_ONE)
    message(STATUS "Building using Vulkan backend")
elseif (BACKEND_METAL)
    add_compile_definitions(METAL GLM_FORCE_DEPTH_ZERO_TO_ONE)
    message(STATUS "Building using Metal backend")
endif ()

# ─── Shader Generation ───────────────────────────────────────────────────────
include(cmake/AtlasShaders.cmake)

add_custom_command(
        OUTPUT ${RUNTIME_SCRIPT_OUTPUT_FILE}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_SOURCE_DIR}/include/atlas/runtime
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/scripts/pack_runtime_scripts.py
        ${RUNTIME_SCRIPT_INPUT_DIR} ${RUNTIME_SCRIPT_OUTPUT_FILE}
        DEPENDS ${RUNTIME_SCRIPT_SOURCES} ${CMAKE_SOURCE_DIR}/scripts/pack_runtime_scripts.py
        COMMENT "Packing runtime scripts into atlasScripts.h"
        VERBATIM
)

add_custom_target(generate_runtime_scripts DEPENDS ${RUNTIME_SCRIPT_OUTPUT_FILE})

# ─── Typst Docs ──────────────────────────────────────────────────────────────
find_program(TYPST_EXECUTABLE typst)
if (TYPST_EXECUTABLE)
    message(STATUS "Found Typst: ${TYPST_EXECUTABLE}")
    file(GLOB_RECURSE TYPST_SOURCES ${CMAKE_SOURCE_DIR}/*.typ)
    if (TYPST_SOURCES)
        set(TYPST_OUTPUT_DIR ${CMAKE_BINARY_DIR}/docs)
        file(MAKE_DIRECTORY ${TYPST_OUTPUT_DIR})
        set(TYPST_OUTPUTS "")
        foreach (TYPST_FILE ${TYPST_SOURCES})
            get_filename_component(TYPST_NAME ${TYPST_FILE} NAME_WE)
            set(PDF_OUTPUT ${TYPST_OUTPUT_DIR}/${TYPST_NAME}.pdf)
            add_custom_command(
                    OUTPUT ${PDF_OUTPUT}
                    COMMAND ${TYPST_EXECUTABLE} compile ${TYPST_FILE} ${PDF_OUTPUT}
                    DEPENDS ${TYPST_FILE}
                    COMMENT "Compiling Typst document: ${TYPST_NAME}.typ -> ${TYPST_NAME}.pdf"
                    VERBATIM
            )
            list(APPEND TYPST_OUTPUTS ${PDF_OUTPUT})
        endforeach ()
        add_custom_target(typst_docs ALL DEPENDS ${TYPST_OUTPUTS})
        message(STATUS "Typst documents will be compiled to: ${TYPST_OUTPUT_DIR}")
    else ()
        message(STATUS "No Typst documents found")
    endif ()
else ()
    message(WARNING "Typst not found - skipping document compilation")
endif ()

# ─── Platform Packages ───────────────────────────────────────────────────────
if (BACKEND_VULKAN)
    find_package(Vulkan REQUIRED)
    message(STATUS "Found Vulkan SDK at ${Vulkan_LIBRARY}")
    message(STATUS "Found Vulkan include dirs at ${Vulkan_INCLUDE_DIRS}")

    # Optional: still find spirv-cross through package manager / SDK.
    # Convert this to FetchContent too later if you want fully source-based Vulkan deps.
    if (APPLE)
        list(APPEND CMAKE_PREFIX_PATH "/opt/homebrew/opt/spirv-cross")
    endif ()
    find_package(spirv_cross_core QUIET)
    find_package(spirv_cross_glsl QUIET)
    find_package(spirv_cross_reflect QUIET)
    if (NOT TARGET spirv-cross-core OR NOT TARGET spirv-cross-glsl OR NOT TARGET spirv-cross-reflect)
        set(SPIRV_CROSS_CLI OFF CACHE BOOL "" FORCE)
        set(SPIRV_CROSS_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
        set(SPIRV_CROSS_ENABLE_C_API OFF CACHE BOOL "" FORCE)
        FetchContent_Declare(
                SPIRV_Cross
                GIT_REPOSITORY https://github.com/KhronosGroup/SPIRV-Cross.git
                GIT_TAG vulkan-sdk-1.4.321.0
                GIT_SHALLOW TRUE
        )
        FetchContent_MakeAvailable(SPIRV_Cross)

        set(ATLAS_SPIRV_CROSS_STUB_DIR "${CMAKE_BINARY_DIR}/generated/spirv-cross-packages")
        foreach (spirv_cross_package spirv_cross_core spirv_cross_glsl spirv_cross_reflect)
            file(CONFIGURE OUTPUT "${ATLAS_SPIRV_CROSS_STUB_DIR}/${spirv_cross_package}Config.cmake" CONTENT
                    "# Targets are provided by Atlas' FetchContent build of SPIRV-Cross.\n")
            set(${spirv_cross_package}_DIR "${ATLAS_SPIRV_CROSS_STUB_DIR}")
        endforeach ()

        set(ATLAS_SPIRV_CROSS_INCLUDE_DIR "${CMAKE_BINARY_DIR}/generated/spirv-cross-include")
        file(GLOB ATLAS_SPIRV_CROSS_HEADERS
                "${spirv_cross_SOURCE_DIR}/*.h" "${spirv_cross_SOURCE_DIR}/*.hpp")
        foreach (spirv_cross_header ${ATLAS_SPIRV_CROSS_HEADERS})
            get_filename_component(spirv_cross_header_name "${spirv_cross_header}" NAME)
            file(CONFIGURE OUTPUT "${ATLAS_SPIRV_CROSS_INCLUDE_DIR}/spirv_cross/${spirv_cross_header_name}" CONTENT
                    "#include \"${spirv_cross_header}\"
")
        endforeach ()
    endif ()
elseif (BACKEND_METAL)
    message(STATUS "Using Metal backend")
endif ()

# ─── Global Includes ─────────────────────────────────────────────────────────
include_directories(
        include
        extern
        extern/quickjs
)

if (NOT BEZEL_NATIVE)
    include_directories(${joltphysics_SOURCE_DIR})
endif ()

# ─── Sources ─────────────────────────────────────────────────────────────────
if (BEZEL_NATIVE)
    file(GLOB_RECURSE BEZEL_SOURCES CONFIGURE_DEPENDS bezel/native/*.cpp)
    message(STATUS "Compiling with Bezel Native")
else ()
    file(GLOB_RECURSE BEZEL_SOURCES CONFIGURE_DEPENDS bezel/jolt/*.cpp)
    message(STATUS "Compiling with Bezel Jolt (Jolt Physics ${JOLT_VERSION})")
endif ()

file(GLOB_RECURSE FINEWAVE_SOURCES CONFIGURE_DEPENDS finewave/*.cpp)
file(GLOB_RECURSE AURORA_SOURCES CONFIGURE_DEPENDS aurora/*.cpp)
file(GLOB_RECURSE HYDRA_SOURCES CONFIGURE_DEPENDS hydra/*.cpp)
file(GLOB_RECURSE ATLAS_SOURCES CONFIGURE_DEPENDS atlas/*.cpp)
file(GLOB_RECURSE PHOTON_SOURCES CONFIGURE_DEPENDS photon/*.cpp)
file(GLOB_RECURSE GRAPHITE_SOURCES CONFIGURE_DEPENDS graphite/*.cpp)
file(GLOB_RECURSE RUNTIME_LIB_SOURCES CONFIGURE_DEPENDS runtime/lib/*.cpp)
file(GLOB_RECURSE RUNTIME_SOURCES CONFIGURE_DEPENDS runtime/executable/*.cpp)
set(QUICKJS_SOURCES
        extern/quickjs/dtoa.c
        extern/quickjs/libregexp.c
        extern/quickjs/libunicode.c
        extern/quickjs/quickjs.c
)

# ─── quickjs ─────────────────────────────────────────────────────────────────
if (ATLAS_BUILD_RUNTIME)
    add_library(quickjs STATIC ${QUICKJS_SOURCES})
    target_include_directories(quickjs PUBLIC ${CMAKE_SOURCE_DIR}/extern/quickjs)

    if (MSVC)
        target_compile_options(quickjs PRIVATE /W0 /experimental:c11atomics)
        target_compile_definitions(quickjs PRIVATE
                _CRT_SECURE_NO_WARNINGS
                WIN32_LEAN_AND_MEAN
                NOMINMAX
                _WIN32_WINNT=0x0601
        )
    elseif (UNIX)
        target_compile_definitions(quickjs PRIVATE _GNU_SOURCE)
        target_compile_options(quickjs PRIVATE -w -Wno-error)
    else ()
        target_compile_options(quickjs PRIVATE -w -Wno-error)
    endif ()
endif ()

# Pick the right OpenAL target name from openal-soft.
set(ATLAS_OPENAL_TARGET "")
if (TARGET OpenAL)
    set(ATLAS_OPENAL_TARGET OpenAL)
elseif (TARGET openal)
    set(ATLAS_OPENAL_TARGET openal)
elseif (TARGET OpenAL::OpenAL)
    set(ATLAS_OPENAL_TARGET OpenAL::OpenAL)
else ()
    message(FATAL_ERROR "Could not determine OpenAL target exported by openal-soft")
endif ()

# Pick SDL static target.
set(ATLAS_SDL_TARGET "")
if (TARGET SDL3::SDL3-static)
    set(ATLAS_SDL_TARGET SDL3::SDL3-static)
elseif (TARGET SDL3::SDL3)
    set(ATLAS_SDL_TARGET SDL3::SDL3)
elseif (TARGET SDL3-static)
    set(ATLAS_SDL_TARGET SDL3-static)
else ()
    message(FATAL_ERROR "Could not determine SDL3 target")
endif ()

# Pick Freetype target.
set(ATLAS_FREETYPE_TARGET "")
if (TARGET Freetype::Freetype)
    set(ATLAS_FREETYPE_TARGET Freetype::Freetype)
elseif (TARGET freetype)
    set(ATLAS_FREETYPE_TARGET freetype)
else ()
    message(FATAL_ERROR "Could not determine Freetype target")
endif ()

# Pick Assimp target.
set(ATLAS_ASSIMP_TARGET "")
if (TARGET assimp::assimp)
    set(ATLAS_ASSIMP_TARGET assimp::assimp)
elseif (TARGET assimp)
    set(ATLAS_ASSIMP_TARGET assimp)
else ()
    message(FATAL_ERROR "Could not determine Assimp target")
endif ()

# Pick glm target.
set(ATLAS_GLM_TARGET "")
if (TARGET glm::glm-header-only)
    set(ATLAS_GLM_TARGET glm::glm-header-only)
elseif (TARGET glm::glm)
    set(ATLAS_GLM_TARGET glm::glm)
elseif (TARGET glm-header-only)
    set(ATLAS_GLM_TARGET glm-header-only)
else ()
    message(FATAL_ERROR "Could not determine GLM target")
endif ()

set(OPAL_BACKEND "${BACKEND}" CACHE STRING "Opal rendering backend" FORCE)
set(SLANG_ENABLE_SPLIT_DEBUG_INFO OFF CACHE BOOL "" FORCE)
if(WIN32 AND BACKEND_VULKAN)
    set(ATLAS_GRAPHICS_SDKS "${CMAKE_CURRENT_SOURCE_DIR}/../GraphicsSDKs" CACHE PATH "Graphics SDK installation")
    if(EXISTS "${ATLAS_GRAPHICS_SDKS}/DLSS/lib/Windows_x86_64/rel/nvngx_dlss.dll")
        set(OPAL_DLSS_ROOT "${ATLAS_GRAPHICS_SDKS}/DLSS" CACHE PATH "NVIDIA DLSS SDK")
    endif()
    set(OPAL_NGX_PROJECT_ID "adbb0a8a-665b-4270-b9d3-3d51f9d18570" CACHE STRING "Atlas NGX project GUID")
    if(EXISTS "${ATLAS_GRAPHICS_SDKS}/FidelityFX-FSR2/bin/ffx_fsr2_api/ffx_fsr2_api_vk_x64.lib")
        set(OPAL_FSR2_ROOT "${ATLAS_GRAPHICS_SDKS}/FidelityFX-FSR2" CACHE PATH "AMD FSR2 API")
    endif()
    if(EXISTS "${ATLAS_GRAPHICS_SDKS}/OptiX/include/optix.h" AND
       EXISTS "${ATLAS_GRAPHICS_SDKS}/CUDA/nvidia/cuda_runtime/lib/x64/cuda.lib")
        set(OPAL_OPTIX_ROOT "${ATLAS_GRAPHICS_SDKS}/OptiX" CACHE PATH "NVIDIA OptiX SDK")
        set(OPAL_CUDA_ROOT "${ATLAS_GRAPHICS_SDKS}/CUDA/nvidia/cuda_runtime" CACHE PATH "NVIDIA CUDA SDK")
    endif()
endif()
add_subdirectory(opal)
if(WIN32 AND BACKEND_VULKAN AND OPAL_DLSS_ROOT)
    add_custom_target(atlas_dlss_runtime
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${OPAL_DLSS_ROOT}/lib/Windows_x86_64/rel/nvngx_dlss.dll"
            "${OPAL_DLSS_ROOT}/lib/Windows_x86_64/rel/nvngx_dlssd.dll"
            "${OPAL_DLSS_ROOT}/lib/Windows_x86_64/rel/nvngx_dlssg.dll"
            "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
        VERBATIM)
    add_dependencies(opal atlas_dlss_runtime)
endif()
if (ATLAS_SPIRV_CROSS_INCLUDE_DIR)
    target_include_directories(opal BEFORE PRIVATE "${ATLAS_SPIRV_CROSS_INCLUDE_DIR}")
endif ()

# --- bezel --------------------
add_library(bezel STATIC ${BEZEL_SOURCES})
add_dependencies(bezel generate_shaders)
target_link_libraries(bezel
        PUBLIC Opal::Opal
        PRIVATE ${ATLAS_SDL_TARGET} ${ATLAS_GLM_TARGET}
)
target_include_directories(bezel PRIVATE ${ATLAS_DEP_INCLUDE_DIRS})

if (BEZEL_NATIVE)
    target_compile_definitions(bezel PRIVATE NATIVE)
else ()
    target_link_libraries(bezel PRIVATE Jolt::Jolt)
    if (ENABLE_FTET_WILD)
        target_include_directories(bezel SYSTEM PRIVATE
                ${CMAKE_CURRENT_SOURCE_DIR}/extern/fTetWild/src)
        target_link_libraries(bezel PRIVATE FloatTetwild)
        target_compile_definitions(bezel PRIVATE ENABLE_FTET_WILD)
    endif ()
    target_compile_definitions(bezel PRIVATE
            JPH_PROFILE_ENABLED=1
            JPH_DEBUG_RENDERER=1
            JPH_OBJECT_STREAM=1
    )
endif ()

# ─── finewave ────────────────────────────────────────────────────────────────
add_library(finewave STATIC ${FINEWAVE_SOURCES})
target_include_directories(finewave PRIVATE ${ATLAS_DEP_INCLUDE_DIRS})
target_link_libraries(finewave PRIVATE
        ${ATLAS_SDL_TARGET}
        ${ATLAS_GLM_TARGET}
        ${ATLAS_OPENAL_TARGET}
        fmt::fmt
)

# ─── photon ──────────────────────────────────────────────────────────────────
add_library(photon STATIC ${PHOTON_SOURCES})
target_link_libraries(photon PRIVATE Opal::Opal ${ATLAS_GLM_TARGET})
target_include_directories(photon PRIVATE ${ATLAS_DEP_INCLUDE_DIRS})
add_dependencies(photon generate_shaders)

# ─── aurora ──────────────────────────────────────────────────────────────────
add_library(aurora STATIC ${AURORA_SOURCES})
target_link_libraries(aurora
        PUBLIC Opal::Opal
        PRIVATE ${ATLAS_GLM_TARGET} ${ATLAS_SDL_TARGET} bezel
)
target_include_directories(aurora PRIVATE ${ATLAS_DEP_INCLUDE_DIRS})
add_dependencies(aurora generate_shaders)
target_link_libraries(photon PRIVATE aurora)

if (BACKEND_VULKAN)
    target_link_libraries(aurora PRIVATE Vulkan::Vulkan)
endif ()

# ─── hydra ───────────────────────────────────────────────────────────────────
add_library(hydra STATIC ${HYDRA_SOURCES})
target_link_libraries(hydra
        PUBLIC Opal::Opal
        PRIVATE ${ATLAS_GLM_TARGET} ${ATLAS_SDL_TARGET} bezel
)
target_include_directories(hydra PRIVATE ${ATLAS_DEP_INCLUDE_DIRS})
add_dependencies(hydra generate_shaders)

if (BACKEND_VULKAN)
    target_link_libraries(hydra PRIVATE Vulkan::Vulkan)
endif ()

# ─── graphite ────────────────────────────────────────────────────────────────
add_library(graphite STATIC ${GRAPHITE_SOURCES})
target_link_libraries(graphite PRIVATE
        ${ATLAS_GLM_TARGET}
        ${ATLAS_SDL_TARGET}
        ${ATLAS_FREETYPE_TARGET}
        ${ATLAS_ASSIMP_TARGET}
)
target_link_libraries(graphite PUBLIC Opal::Opal)
target_include_directories(graphite PRIVATE ${ATLAS_DEP_INCLUDE_DIRS})
add_dependencies(graphite generate_shaders)

# ─── atlas ───────────────────────────────────────────────────────────────────
add_library(atlas STATIC ${ATLAS_SOURCES})
add_dependencies(atlas generate_shaders)

target_link_libraries(atlas
        PUBLIC
        ${ATLAS_SDL_TARGET}
        ${ATLAS_GLM_TARGET}
        bezel
        finewave
        aurora
        hydra
        Opal::Opal
        ${ATLAS_FREETYPE_TARGET}
        ${ATLAS_ASSIMP_TARGET}
        photon
        graphite
)

if (NOT BEZEL_NATIVE)
    target_link_libraries(atlas PUBLIC Jolt::Jolt)
endif ()

# Hydra calls Atlas ParticleEmitter methods. Declare both sides of the
# static-library cycle so single-pass linkers rescan the archives.
target_link_libraries(hydra PRIVATE atlas)

add_library(Atlas::Atlas ALIAS atlas)
target_include_directories(atlas BEFORE PUBLIC "${SHADER_GENERATED_INCLUDE_DIR}")
target_include_directories(atlas PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/extern
        ${ATLAS_DEP_INCLUDE_DIRS}
)
if (BEZEL_NATIVE)
    target_compile_definitions(atlas PUBLIC BEZEL_NATIVE)
else ()
    target_compile_definitions(atlas PUBLIC
            JPH_PROFILE_ENABLED=1 JPH_DEBUG_RENDERER=1 JPH_OBJECT_STREAM=1)
endif ()

if (BACKEND_VULKAN)
    target_link_libraries(atlas PRIVATE Vulkan::Vulkan)
    if (APPLE)
        message(STATUS "Configuring MoltenVK for macOS")
        target_compile_definitions(atlas PRIVATE VK_USE_PLATFORM_MACOS_MVK)
    endif ()
endif ()

target_compile_definitions(atlas PRIVATE ATLAS_LIB GL_SILENT_DEPRECATION)
if (NOT MSVC)
    target_compile_options(atlas PRIVATE -Wno-overlength-strings)
endif ()

if (WIN32)
    target_compile_definitions(atlas PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
    target_link_libraries(atlas PRIVATE ws2_32 psapi)
elseif (APPLE)
    if (BACKEND_VULKAN)
        target_link_libraries(atlas PRIVATE
                "-framework Cocoa"
                "-framework IOKit"
                "-framework QuartzCore"
        )
    endif ()
elseif (UNIX)
    target_link_libraries(atlas PRIVATE dl pthread)
endif ()

# ─── runtime_lib ─────────────────────────────────────────────────────────────
if (ATLAS_BUILD_RUNTIME)
    add_library(runtime_lib SHARED ${RUNTIME_LIB_SOURCES})
    set_property(SOURCE runtime/lib/c_api.cpp APPEND PROPERTY
            COMPILE_DEFINITIONS ATLAS_BUILD_REVISION="${ATLAS_BUILD_REVISION}"
    )
    target_link_libraries(runtime_lib
            PUBLIC atlas
            PRIVATE quickjs fmt::fmt
    )
    target_compile_definitions(runtime_lib PRIVATE
            RUNTIME_LIB
            JPH_PROFILE_ENABLED=1
            JPH_DEBUG_RENDERER=1
            JPH_OBJECT_STREAM=1
    )
    add_dependencies(runtime_lib generate_shaders generate_runtime_scripts)
    target_include_directories(runtime_lib PUBLIC ${CMAKE_SOURCE_DIR}/extern/quickjs)
    target_include_directories(runtime_lib PRIVATE ${ATLAS_DEP_INCLUDE_DIRS})
    set_target_properties(runtime_lib PROPERTIES
            OUTPUT_NAME runtime
            PREFIX ""
            WINDOWS_EXPORT_ALL_SYMBOLS ON
    )

    # ─── runtime executable ──────────────────────────────────────────────────────
    add_executable(atlasrun ${RUNTIME_SOURCES})
    target_link_libraries(atlasrun PRIVATE runtime_lib)
    target_compile_definitions(atlasrun PRIVATE
            RUNTIME_BIN
            JPH_PROFILE_ENABLED=1
            JPH_DEBUG_RENDERER=1
            JPH_OBJECT_STREAM=1
    )
    target_include_directories(atlasrun PRIVATE ${CMAKE_SOURCE_DIR}/runtime/include)
    target_include_directories(atlasrun PRIVATE ${ATLAS_DEP_INCLUDE_DIRS})
    add_dependencies(atlasrun generate_shaders)
endif ()

if (ATLAS_BUILD_TESTS)
    add_subdirectory(tests)
endif ()

if (ATLAS_BUILD_EDITOR)
    add_subdirectory(editor)
endif ()

if (WIN32 AND ATLAS_BUILD_EDITOR)
    set(ATLAS_WINDOWS_RUNTIME_DLLS
            "$<TARGET_RUNTIME_DLLS:AtlasEditor>"
            "$<TARGET_RUNTIME_DLLS:atlasrun>"
    )
    if (TARGET slang)
        list(APPEND ATLAS_WINDOWS_RUNTIME_DLLS "$<TARGET_FILE:slang>")
    endif ()
    file(GENERATE
            OUTPUT "${CMAKE_BINARY_DIR}/atlas-runtime-dlls-$<CONFIG>.txt"
            CONTENT "$<JOIN:${ATLAS_WINDOWS_RUNTIME_DLLS},\n>\n"
    )
endif ()
