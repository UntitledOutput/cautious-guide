find_package(unofficial-enet CONFIG REQUIRED)
find_package(CURL REQUIRED)


file(GLOB_RECURSE NET_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/include/*.hpp
)

add_library(engine_net STATIC ${NET_SOURCES})

target_include_directories(engine_net
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(engine_net
        PUBLIC
        engine_core
        PRIVATE
        unofficial::enet::enet
        CURL::libcurl
)

if (WIN32)
    target_link_libraries(engine_net PUBLIC ws2_32 winmm)
endif()

target_compile_features(engine_net PUBLIC cxx_std_20)

target_precompile_headers(engine_net PRIVATE ${ENGINE_PCH_HEADERS})

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${NET_SOURCES})
