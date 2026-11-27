if (APPLE)
    set(engine_rhi_gl_default OFF)
    set(engine_rhi_metal_default ON)
else()
    set(engine_rhi_gl_default ON)
    set(engine_rhi_metal_default OFF)
endif()
option(ENGINE_RHI_GL "Build the OpenGL 4.5 renderer backend" ${engine_rhi_gl_default})
option(ENGINE_RHI_METAL "Build the Metal renderer backend" ${engine_rhi_metal_default})

if (APPLE AND ENGINE_RHI_GL)
    message(FATAL_ERROR "ENGINE_RHI_GL can't be used on macOS: the renderer needs OpenGL 4.5 and macOS stops at 4.1")
endif()
if (NOT APPLE AND ENGINE_RHI_METAL)
    message(FATAL_ERROR "ENGINE_RHI_METAL is only available on macOS")
endif()
if (NOT ENGINE_RHI_GL AND NOT ENGINE_RHI_METAL)
    message(FATAL_ERROR "enable at least one renderer backend (ENGINE_RHI_GL or ENGINE_RHI_METAL)")
endif()

option(ENGINE_SHADER_HOT_RELOAD "Link the shader compiler into non-Release builds for hot reload" ON)
set(ENGINE_SHADER_OUTPUT_DIR "${CMAKE_BINARY_DIR}/shaders" CACHE INTERNAL "")

find_package(Stb REQUIRED)
find_path(TINYGLTF_INCLUDE_DIRS "tiny_gltf.h")
find_package(unofficial-enet CONFIG REQUIRED)

file(GLOB_RECURSE ENGINE_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/include/*.hpp
)

list(FILTER ENGINE_SOURCES EXCLUDE REGEX "/src/graphics/(gl|mtl)/")

add_library(engine STATIC ${ENGINE_SOURCES})

target_include_directories(engine
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${STB_INCLUDE_DIRS}
        ${TINYGLTF_INCLUDE_DIRS}
        ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/gif-h
)

target_link_libraries(engine
    PUBLIC
        engine_core
        engine_platform
        formats
    PRIVATE
        unofficial::enet::enet
        engine_shader_format
)

target_compile_definitions(engine PRIVATE
    $<$<NOT:$<CONFIG:Release>>:ENGINE_SHADER_OUTPUT_DIR="${ENGINE_SHADER_OUTPUT_DIR}">
)
if (ENGINE_SHADER_HOT_RELOAD)
    target_link_libraries(engine PRIVATE $<$<NOT:$<CONFIG:Release>>:engine_shaderc>)
    target_compile_definitions(engine PRIVATE $<$<NOT:$<CONFIG:Release>>:ENGINE_SHADER_HOT_RELOAD=1>)
endif()

if (ENGINE_RHI_GL)
    find_package(OpenGL REQUIRED)
    file(GLOB ENGINE_GL_SOURCES CONFIGURE_DEPENDS
        ${CMAKE_CURRENT_SOURCE_DIR}/src/graphics/gl/*.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/graphics/gl/*.hpp
    )
    target_sources(engine PRIVATE ${ENGINE_GL_SOURCES})
    target_link_libraries(engine PRIVATE glad OpenGL::GL)
    target_compile_definitions(engine PRIVATE ENGINE_RHI_GL=1)
    list(APPEND ENGINE_SOURCES ${ENGINE_GL_SOURCES})
endif()

if (ENGINE_RHI_METAL)
    include(${PROJECT_SOURCE_DIR}/cmake/metal_cpp.cmake)
    file(GLOB ENGINE_METAL_SOURCES CONFIGURE_DEPENDS
        ${CMAKE_CURRENT_SOURCE_DIR}/src/graphics/mtl/*.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/graphics/mtl/*.hpp
    )
    file(GLOB ENGINE_METAL_OBJCXX_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/graphics/mtl/*.mm)
    set_source_files_properties(${ENGINE_METAL_OBJCXX_SOURCES} PROPERTIES
        LANGUAGE CXX
        COMPILE_OPTIONS "-xobjective-c++"
    )
    target_sources(engine PRIVATE ${ENGINE_METAL_SOURCES} ${ENGINE_METAL_OBJCXX_SOURCES})
    target_link_libraries(engine PRIVATE metal_cpp)
    target_compile_definitions(engine PRIVATE ENGINE_RHI_METAL=1)
    set_source_files_properties(${ENGINE_METAL_SOURCES} ${ENGINE_METAL_OBJCXX_SOURCES} PROPERTIES
        SKIP_PRECOMPILE_HEADERS ON
    )
    list(APPEND ENGINE_SOURCES ${ENGINE_METAL_SOURCES} ${ENGINE_METAL_OBJCXX_SOURCES})
endif()

if (WIN32)
    target_link_libraries(engine PUBLIC ws2_32)
endif()

target_compile_features(engine PUBLIC cxx_std_20)

target_compile_definitions(engine PRIVATE
    TINYGLTF_NO_STB_IMAGE
    TINYGLTF_NO_STB_IMAGE_WRITE
)

target_compile_options(engine PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/W4>
    $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra>
)

target_precompile_headers(engine PRIVATE ${ENGINE_PCH_HEADERS})

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${ENGINE_SOURCES})
