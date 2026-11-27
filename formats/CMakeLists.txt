file(GLOB_RECURSE FORMATS_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/include/*.hpp
)

add_library(formats STATIC ${FORMATS_SOURCES})

target_include_directories(formats
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(formats PUBLIC engine_core)

target_compile_features(formats PUBLIC cxx_std_20)

target_precompile_headers(formats PRIVATE ${GAMBIT_PCH_HEADERS})

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${FORMATS_SOURCES})
