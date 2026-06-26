cmake_minimum_required(VERSION 3.25)
project(grove VERSION 1.0.0 LANGUAGES C CXX)

include(GNUInstallDirs)
include(cmake/GroveOptions.cmake)
include(cmake/GroveVendorLLVM.cmake)
include(cmake/GroveRuntime.cmake)

add_subdirectory(gvc)
grove_add_target_pack()

add_subdirectory(fmt)
if(GROVE_BUILD_SERVER)
  add_subdirectory(server)
endif()
add_subdirectory(grove)

grove_install_runtime_tree()
