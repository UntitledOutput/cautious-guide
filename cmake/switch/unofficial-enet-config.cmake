# enet from the switch-enet package under the name vcpkg gives it
if(NOT TARGET unofficial::enet::enet)
    find_path(ENET_INCLUDE_DIR enet/enet.h REQUIRED)
    find_library(ENET_LIBRARY enet REQUIRED)

    add_library(unofficial::enet::enet STATIC IMPORTED GLOBAL)
    set_target_properties(unofficial::enet::enet PROPERTIES
        IMPORTED_LOCATION "${ENET_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${ENET_INCLUDE_DIR}"
    )
endif()
set(unofficial-enet_FOUND TRUE)
