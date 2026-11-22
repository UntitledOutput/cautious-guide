cmake_minimum_required(VERSION 3.25)
cmake_policy(SET CMP0141 NEW)
project(GambitPC VERSION 0.1 LANGUAGES C CXX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if (MSVC)
    add_compile_options(/W0 /MP)
else()
    add_compile_options(-w)
endif()

if (MSVC)
    set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug>:EditAndContinue>$<$<NOT:$<CONFIG:Debug>>:ProgramDatabase>")
    add_link_options($<$<CONFIG:Debug>:/INCREMENTAL> $<$<CONFIG:Debug>:/DEBUG:FULL>)
endif()

add_subdirectory(third_party/glad)
add_subdirectory(third_party/imgui_sdl2)

add_subdirectory(engine)
add_subdirectory(game)
#add_subdirectory(tests)

target_precompile_headers(engine PRIVATE
    <string> <vector> <memory> <unordered_map> <span>
    <filesystem> <functional> <variant> <array>
)
target_precompile_headers(game PRIVATE
    <string> <vector> <memory> <unordered_map> <span>
    <filesystem> <functional> <variant> <array>
)