find_package(SDL2 CONFIG REQUIRED)
find_package(nfd CONFIG REQUIRED)
find_package(CURL REQUIRED)
find_path(PICOSHA2_INCLUDE_DIRS "picosha2.h")
find_package(libzip CONFIG REQUIRED)

file(GLOB_RECURSE INSTALLER_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/include/*.hpp
)

add_executable(installer ${INSTALLER_SOURCES})

target_include_directories(installer PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_compile_definitions(installer PRIVATE GAMBIT_VERSION="${PROJECT_VERSION}")

target_link_libraries(installer PRIVATE formats engine_platform SDL2::SDL2main)
target_link_libraries(installer PRIVATE nfd::nfd)
target_include_directories(installer PRIVATE ${PICOSHA2_INCLUDE_DIRS})
target_link_libraries(installer PRIVATE CURL::libcurl libzip::zip)

target_precompile_headers(installer PRIVATE ${GAMBIT_PCH_HEADERS})

function(embed_directory target dir)
    file(GLOB_RECURSE inputs CONFIGURE_DEPENDS "${dir}/*")
    set(out "${CMAKE_CURRENT_BINARY_DIR}/embedded/embedded_data.cpp")
    add_custom_command(
        OUTPUT "${out}"
        COMMAND ${CMAKE_COMMAND} "-DINPUT_DIR=${dir}" "-DOUTPUT=${out}" -P "${PROJECT_SOURCE_DIR}/cmake/embed_dir.cmake"
        DEPENDS ${inputs} "${PROJECT_SOURCE_DIR}/cmake/embed_dir.cmake"
        COMMENT "Embedding ${dir}"
        VERBATIM)
    target_sources(${target} PRIVATE "${out}")
    set_source_files_properties("${out}" PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
endfunction()

embed_directory(installer "${CMAKE_CURRENT_SOURCE_DIR}/assets")

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${INSTALLER_SOURCES})
