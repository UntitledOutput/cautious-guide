find_package(doctest CONFIG REQUIRED)
find_package(glslang CONFIG REQUIRED)

file(GLOB_RECURSE TEST_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp
)

add_executable(EngineTests ${TEST_SOURCES})
target_link_libraries(EngineTests PRIVATE engine doctest::doctest engine_shaderc glslang::glslang
    glslang::glslang-default-resource-limits)
target_compile_definitions(EngineTests PRIVATE
    ENGINE_TEST_SHADER_DIR="${ENGINE_SHADER_OUTPUT_DIR}"
    ENGINE_TEST_SHADER_SOURCE="${PROJECT_SOURCE_DIR}/game/runtime_dir/assets/shaders"
)
add_dependencies(EngineTests game_shaders)
add_test(NAME EngineTests COMMAND EngineTests)
