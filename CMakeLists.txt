cmake_minimum_required(VERSION 3.25)
cmake_policy(SET CMP0141 NEW)
project(Engine VERSION 0.1 LANGUAGES C CXX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(ENGINE_BUILD_TESTS "Build the engine test suite" OFF)

if(PROJECT_IS_TOP_LEVEL)
    if(NOT CMAKE_CXX_COMPILER_LAUNCHER)
        find_program(CCACHE_PROGRAM ccache)
        if(CCACHE_PROGRAM)
            set(CMAKE_C_COMPILER_LAUNCHER "${CCACHE_PROGRAM}")
            set(CMAKE_CXX_COMPILER_LAUNCHER "${CCACHE_PROGRAM}")
        endif()
    endif()

    if(CMAKE_CXX_COMPILER_LAUNCHER MATCHES "ccache")
        if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            add_compile_options(-fpch-preprocess)
        elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
            add_compile_options("SHELL:-Xclang -fno-pch-timestamp")
        endif()
    endif()

    if (WIN32)
        add_compile_definitions(NOMINMAX)
    endif()

    if (MSVC)
        add_compile_options(/W0)
        if(CMAKE_GENERATOR MATCHES "Visual Studio")
            add_compile_options(/MP)
        endif()
        if(NOT DEFINED CMAKE_MSVC_DEBUG_INFORMATION_FORMAT)
            set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug>:EditAndContinue>$<$<NOT:$<CONFIG:Debug>>:ProgramDatabase>")
        endif()
        add_link_options($<$<CONFIG:Debug>:/INCREMENTAL> $<$<CONFIG:Debug>:/DEBUG:FULL>)
    else()
        add_compile_options(-w)
    endif()
endif()

set(ENGINE_PCH_HEADERS
    <string> <vector> <memory> <unordered_map> <span>
    <filesystem> <functional> <variant> <array>
)

if(CMAKE_DISABLE_PRECOMPILE_HEADERS AND MSVC)
    foreach(header IN LISTS ENGINE_PCH_HEADERS)
        string(REGEX REPLACE "^<(.*)>$" "\\1" header "${header}")
        add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/FI${header}>")
    endforeach()
endif()

set(ENGINE_SHADER_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/engine/shaders" CACHE INTERNAL "")

if(NINTENDO_SWITCH)
    include(cmake/switch/switch.cmake)
else()
    add_subdirectory(third_party/glad)
endif()
add_subdirectory(third_party/imgui_sdl2)
add_subdirectory(third_party/miniaudio)

add_subdirectory(tools/shaderc)
add_subdirectory(core)
add_subdirectory(platform)
add_subdirectory(net)
add_subdirectory(engine)

include(cmake/shaders.cmake)
engine_compile_shaders(engine_shaders
    MANIFEST "${ENGINE_SHADER_SOURCE_DIR}/programs.json"
    SOURCE_DIRS "${ENGINE_SHADER_SOURCE_DIR}"
    OUTPUT_DIR "${ENGINE_SHADER_OUTPUT_DIR}"
)

if (ENGINE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
