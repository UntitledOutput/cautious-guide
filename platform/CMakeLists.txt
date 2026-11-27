find_package(SDL2 CONFIG REQUIRED)
find_package(OpenGL REQUIRED)
find_package(imgui CONFIG REQUIRED)

file(GLOB_RECURSE PLATFORM_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/include/*.hpp
)

add_library(engine_platform STATIC ${PLATFORM_SOURCES})

target_include_directories(engine_platform
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(engine_platform
    PUBLIC
        engine_core
        glad
        imgui_sdl2
        imgui::imgui
        $<IF:$<TARGET_EXISTS:SDL2::SDL2>,SDL2::SDL2,SDL2::SDL2-static>
    PRIVATE
        OpenGL::GL
)

if (WIN32)
    target_link_libraries(engine_platform PUBLIC winmm)
endif()

target_compile_features(engine_platform PUBLIC cxx_std_20)

target_precompile_headers(engine_platform PRIVATE ${ENGINE_PCH_HEADERS})

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${PLATFORM_SOURCES})
