add_executable(grove
  src/cli/main.c
  src/cli/terminal.c
  src/cli/overview.c
  src/cli/command_help.c
  src/cli/commands.c
  src/cli/paths.c
  src/cli/invoke.c
  src/cli/inspect.c
  src/format/format.c
)
target_include_directories(grove PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include" "${CMAKE_SOURCE_DIR}/gvc/include" "${CMAKE_SOURCE_DIR}/fmt/include")
if(GROVE_BUILD_SERVER)
  target_include_directories(grove PRIVATE "${CMAKE_SOURCE_DIR}/server/include")
  target_link_libraries(grove PRIVATE grove_server grove_fmt grove_analysis)
  target_compile_definitions(grove PRIVATE GROVE_HAS_SERVER=1)
else()
  target_link_libraries(grove PRIVATE grove_fmt grove_analysis)
endif()
target_compile_definitions(grove PRIVATE _GNU_SOURCE GROVE_VERSION="${GROVE_RELEASE_VERSION}")
target_compile_options(grove PRIVATE -Wall -Wextra -Wpedantic -Wno-unused-parameter)
set_target_properties(grove PROPERTIES OUTPUT_NAME "grove" RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
install(TARGETS grove RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
