find_package(nlohmann_json CONFIG REQUIRED)

add_library(engine_shader_format STATIC
    include/shaderc/shader_program.hpp
    src/shader_program.cpp
)
if(NOT NINTENDO_SWITCH)
    target_sources(engine_shader_format PRIVATE include/shaderc/dksh.hpp src/dksh.cpp)
endif()
target_include_directories(engine_shader_format PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(engine_shader_format PUBLIC nlohmann_json::nlohmann_json)
target_compile_features(engine_shader_format PUBLIC cxx_std_20)

# the compiler runs on the PC and the Switch only loads its output
if(NINTENDO_SWITCH)
    return()
endif()

find_package(glslang CONFIG REQUIRED)
find_package(spirv_cross_core CONFIG REQUIRED)
find_package(spirv_cross_glsl CONFIG REQUIRED)
find_package(spirv_cross_msl CONFIG REQUIRED)

add_library(engine_shaderc STATIC
    include/shaderc/shader_compiler.hpp
    src/shader_compiler.cpp
)
target_include_directories(engine_shaderc PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(engine_shaderc
    PUBLIC
        engine_shader_format
    PRIVATE
        glslang::glslang
        glslang::SPIRV
        glslang::glslang-default-resource-limits
        spirv-cross-msl
        spirv-cross-glsl
        spirv-cross-core
)

add_executable(shaderc src/main.cpp)
target_link_libraries(shaderc PRIVATE engine_shaderc)
