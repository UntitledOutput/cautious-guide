cmake_minimum_required(VERSION 3.25)
cmake_policy(SET CMP0141 NEW)
project(GambitPC VERSION 0.1 LANGUAGES C CXX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(GAMBIT_BUILD_TESTS "Build the engine test suite" OFF)
option(GAMBIT_PACKAGE_ON_BUILD "Zip the game and write its manifest after every build" ON)

if (MSVC)
    add_compile_options(/W0 /MP)
    set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug>:EditAndContinue>$<$<NOT:$<CONFIG:Debug>>:ProgramDatabase>")
    add_link_options($<$<CONFIG:Debug>:/INCREMENTAL> $<$<CONFIG:Debug>:/DEBUG:FULL>)
else()
    add_compile_options(-w)
endif()

set(GAMBIT_PCH_HEADERS
    <string> <vector> <memory> <unordered_map> <span>
    <filesystem> <functional> <variant> <array>
)

add_subdirectory(third_party/glad)
add_subdirectory(third_party/imgui_sdl2)

add_subdirectory(tools/shaderc)
add_subdirectory(core)
add_subdirectory(platform)
add_subdirectory(formats)
add_subdirectory(engine)
add_subdirectory(game)
add_subdirectory(tools/installer)

if (GAMBIT_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
