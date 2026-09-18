add_library(miniaudio STATIC miniaudio.c)

target_include_directories(miniaudio SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

target_compile_definitions(miniaudio PUBLIC
        MA_NO_DEVICE_IO
        MA_NO_ENCODING
        MA_NO_GENERATION
)

find_package(Threads REQUIRED)
target_link_libraries(miniaudio PUBLIC Threads::Threads ${CMAKE_DL_LIBS})

if(UNIX AND NOT APPLE)
    target_link_libraries(miniaudio PUBLIC m)
endif()