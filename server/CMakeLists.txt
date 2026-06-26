add_library(grove_server STATIC
  src/server_main.c
  src/protocol/json.c
  src/workspace/document.c
  src/workspace/sdk.c
  src/workspace/index.c
  src/workspace/completion.c
  src/analysis/lexer.c
  src/analysis/inference.c
)
target_include_directories(grove_server PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include" PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/gvc/include" "${CMAKE_SOURCE_DIR}/fmt/include")
target_link_libraries(grove_server PRIVATE grove_fmt grove_analysis)
target_compile_definitions(grove_server PRIVATE
  _GNU_SOURCE
  GROVE_VERSION="${GROVE_RELEASE_VERSION}"
)
target_compile_options(grove_server PRIVATE -Wall -Wextra -Wpedantic -Wno-unused-parameter)
