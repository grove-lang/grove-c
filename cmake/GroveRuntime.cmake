function(grove_add_target_pack)
  set(target_pack "${CMAKE_SOURCE_DIR}/targets/${GROVE_TARGET}")
  if(NOT EXISTS "${target_pack}/CMakeLists.txt")
    message(FATAL_ERROR "Grove target pack is missing a CMake payload: ${target_pack}")
  endif()

  add_subdirectory("${target_pack}" "${CMAKE_BINARY_DIR}/target-pack/${GROVE_TARGET}")
  if(TARGET grove_target_runtime AND TARGET gvc)
    add_dependencies(gvc grove_target_runtime)
  endif()
endfunction()

function(grove_install_runtime_tree)
  install(DIRECTORY "${CMAKE_SOURCE_DIR}/toolchain/" DESTINATION "${GROVE_TOOLCHAIN_REL}")
  install(DIRECTORY "${CMAKE_SOURCE_DIR}/docs/" DESTINATION "${CMAKE_INSTALL_DATADIR}/grove/docs")

  set(runtime_dirs [=[
file(MAKE_DIRECTORY "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/@GROVE_RUNTIME_REL@/targets/@GROVE_TARGET@/crt")
file(MAKE_DIRECTORY "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/@GROVE_RUNTIME_REL@/targets/@GROVE_TARGET@/lib")
file(MAKE_DIRECTORY "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/@GROVE_RUNTIME_REL@/.cache")
]=])
  string(CONFIGURE "${runtime_dirs}" runtime_dirs @ONLY)
  install(CODE "${runtime_dirs}")
endfunction()
