find_package(SDL2 CONFIG REQUIRED)

file(GLOB_RECURSE GAME_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/include/*.hpp
)

add_executable(game ${GAME_SOURCES})

target_include_directories(game PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(game PRIVATE engine formats SDL2::SDL2main)

target_precompile_headers(game PRIVATE ${GAMBIT_PCH_HEADERS})

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${GAME_SOURCES})

add_custom_target(copy_runtime
    COMMAND ${CMAKE_COMMAND} -E rm -rf "$<TARGET_FILE_DIR:game>/assets"
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/runtime_dir"
        "$<TARGET_FILE_DIR:game>"
)
add_dependencies(game copy_runtime)

include(${PROJECT_SOURCE_DIR}/cmake/shaders.cmake)
gambit_compile_shaders(game_shaders
    MANIFEST "${CMAKE_CURRENT_SOURCE_DIR}/runtime_dir/assets/shaders/programs.json"
    SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/runtime_dir/assets/shaders"
    OUTPUT_DIR "${GAMBIT_SHADER_OUTPUT_DIR}"
)
add_custom_target(copy_shaders
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
        "${GAMBIT_SHADER_OUTPUT_DIR}"
        "$<TARGET_FILE_DIR:game>/assets/shaders/compiled"
)
add_dependencies(copy_shaders game_shaders copy_runtime)
add_dependencies(game copy_shaders)

set_target_properties(game PROPERTIES
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/runtime_dir"
)

if (WIN32)
    set(GAMBIT_PLATFORM "windows-x64")
elseif (APPLE)
    if (CMAKE_OSX_ARCHITECTURES)
        set(gambit_arch "${CMAKE_OSX_ARCHITECTURES}")
    else()
        set(gambit_arch "${CMAKE_SYSTEM_PROCESSOR}")
    endif()
    if (gambit_arch MATCHES "arm64")
        set(GAMBIT_PLATFORM "macos-arm64")
    else()
        set(GAMBIT_PLATFORM "macos-x64")
    endif()
else()
    set(GAMBIT_PLATFORM "linux-x64")
endif()

if (GAMBIT_PACKAGE_ON_BUILD)
    set(gambit_package_all ALL)
endif()

add_custom_target(package_game ${gambit_package_all}
    COMMAND ${CMAKE_COMMAND}
        "-DCONFIG_FILE=${PROJECT_SOURCE_DIR}/game.json"
        "-DGAME_DIR=$<TARGET_FILE_DIR:game>"
        "-DEXECUTABLE=$<TARGET_FILE_NAME:game>"
        "-DVERSION=${PROJECT_VERSION}"
        "-DPLATFORM=${GAMBIT_PLATFORM}"
        "-DBUILD_CONFIG=$<CONFIG>"
        "-DOUTPUT_DIR=${CMAKE_BINARY_DIR}/dist"
        "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "-DCOMPILER=${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}"
        -P "${PROJECT_SOURCE_DIR}/cmake/package_game.cmake"
    DEPENDS "${PROJECT_SOURCE_DIR}/game.json" "${PROJECT_SOURCE_DIR}/cmake/package_game.cmake"
    COMMENT "Packaging game"
    VERBATIM
)
add_dependencies(package_game game)
