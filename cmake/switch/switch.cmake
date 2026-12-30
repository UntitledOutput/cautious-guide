# points find_package at the libraries devkitPro ships for the Switch
include_guard(DIRECTORY)
list(PREPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_LIST_DIR}")
set(unofficial-enet_DIR "${CMAKE_CURRENT_LIST_DIR}" CACHE PATH "" FORCE)

# the packed shaders come as assembly
enable_language(ASM)

# there is no libdl because everything is linked in
set(CMAKE_DL_LIBS "")
