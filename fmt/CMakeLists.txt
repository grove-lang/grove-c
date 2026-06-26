add_library(grove_fmt STATIC
  src/token.c
  src/layout.c
  src/writer.c
  src/render.c
  src/line_scan.c
  src/file.c
  src/printer.c
)
target_include_directories(grove_fmt PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include" PRIVATE "${CMAKE_SOURCE_DIR}/gvc/include")
target_link_libraries(grove_fmt PUBLIC grove_analysis)
target_compile_definitions(grove_fmt PRIVATE _GNU_SOURCE)
target_compile_options(grove_fmt PRIVATE -Wall -Wextra -Wpedantic -Wno-unused-parameter)
