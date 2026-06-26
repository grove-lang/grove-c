set(GROVE_SUPPORT_SOURCES
  src/support/arena.c src/support/buffer.c src/support/fs.c src/support/path.c
  src/support/process.c src/support/str.c src/support/vec.c
)
set(GROVE_SOURCE_SOURCES src/source/file.c src/source/location.c src/source/manager.c src/source/span.c)
set(GROVE_TOOLCHAIN_SOURCES src/toolchain/layout.c src/toolchain/manifest.c src/toolchain/discover.c src/toolchain/target.c)
set(GROVE_DIAG_SOURCES src/diag/diag.c src/diag/render.c)
set(GROVE_LEX_SOURCES src/lex/lexer.c src/lex/token.c)
set(GROVE_AST_SOURCES src/ast/ast.c src/ast/dump.c)
set(GROVE_PARSE_SOURCES src/parse/parser.c src/parse/parse_module.c src/parse/parse_decl.c src/parse/parse_expr.c src/parse/parse_stmt.c src/parse/parse_type.c src/parse/parse_pattern.c)
set(GROVE_MODULE_SOURCES src/module/module_cache.c src/module/module_graph.c src/module/module_load.c src/module/import_resolve.c src/module/prelude.c src/module/report.c)
set(GROVE_RESOLVE_SOURCES src/resolve/scope.c src/resolve/resolve_module.c src/resolve/resolve_decl.c src/resolve/resolve_expr.c src/resolve/resolve_type.c src/resolve/symbol.c)
set(GROVE_SEMA_SOURCES src/sema/type.c src/sema/type_table.c src/sema/check_module.c src/sema/check_decl.c src/sema/check_expr.c src/sema/check_stmt.c src/sema/check_call.c src/sema/check_comptime.c src/sema/coerce.c src/sema/generic.c src/sema/aggregate.c src/sema/traits.c src/sema/warnings.c)
set(GROVE_LOWER_SOURCES src/lower/desugar.c src/lower/lower_module.c src/lower/lower_decl.c src/lower/lower_expr.c src/lower/format_args.c src/lower/lower_stmt.c src/lower/const_fold.c)
set(GROVE_IR_SOURCES src/ir/ir.c src/ir/builder.c src/ir/verify.c src/ir/dump.c)
set(GROVE_BACKEND_SOURCES src/backend/llvm/context.c src/backend/llvm/types.c src/backend/llvm/emit_module.c src/backend/llvm/emit_decl.c src/backend/llvm/emit_value.c src/backend/llvm/emit_expr.c src/backend/llvm/emit_try.c src/backend/llvm/emit_call.c src/backend/llvm/emit_stmt.c src/backend/llvm/emit_output.c src/backend/llvm/link.c src/backend/llvm/optimize.c)
set(GROVE_DRIVER_SOURCES src/driver/compile_unit.c src/driver/depfile.c src/driver/run_artifact.c src/driver/artifact.c src/driver/toolchain.c)
set(GROVE_CLI_SOURCES src/cli/cli.c src/cli/help.c src/cli/runtime.c src/cli/options.c src/cli/command_build.c src/cli/command_check.c src/cli/command_run.c src/cli/command_compile.c src/cli/command_inspect.c src/cli/command_fmt.c src/cli/command_toolchain.c src/cli/command_target.c src/cli/command_cache.c)

add_library(grove_analysis STATIC
  ${GROVE_SUPPORT_SOURCES} ${GROVE_TOOLCHAIN_SOURCES} ${GROVE_SOURCE_SOURCES} ${GROVE_DIAG_SOURCES}
  ${GROVE_LEX_SOURCES} ${GROVE_AST_SOURCES} ${GROVE_PARSE_SOURCES}
  ${GROVE_MODULE_SOURCES} ${GROVE_RESOLVE_SOURCES}
  ${GROVE_SEMA_SOURCES} ${GROVE_LOWER_SOURCES}
  src/driver/session.c src/driver/analysis.c src/analysis_directives.c
)
target_include_directories(grove_analysis PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_definitions(grove_analysis PUBLIC
  _GNU_SOURCE
)
target_compile_options(grove_analysis PRIVATE -Wall -Wextra -Wpedantic -Wno-unused-parameter)

if(GROVE_BUILD_GVC)
  if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "gvc currently supports Linux hosts only; got ${CMAKE_SYSTEM_NAME}.")
  endif()
  file(REAL_PATH "${GROVE_VENDOR_LLVM_ROOT}" GROVE_VENDOR_LLVM_ROOT)
  set(GROVE_VENDOR_LLVM_CMAKE_DIR "${GROVE_VENDOR_LLVM_ROOT}/lib/cmake/llvm")
  foreach(_required "${GROVE_VENDOR_LLVM_ROOT}/include/llvm-c/Core.h" "${GROVE_VENDOR_LLVM_ROOT}/include/llvm/Config/llvm-config.h" "${GROVE_VENDOR_LLVM_ROOT}/lib/libLLVMCore.a" "${GROVE_VENDOR_LLVM_CMAKE_DIR}/LLVMConfig.cmake")
    if(NOT EXISTS "${_required}")
      message(FATAL_ERROR "Grove requires vendored static LLVM 22.1.6. Missing: ${_required}")
    endif()
  endforeach()
  file(GLOB GROVE_VENDOR_LLVM_ARCHIVES LIST_DIRECTORIES FALSE "${GROVE_VENDOR_LLVM_ROOT}/lib/libLLVM*.a")
  list(SORT GROVE_VENDOR_LLVM_ARCHIVES)
  if(NOT GROVE_VENDOR_LLVM_ARCHIVES)
    message(FATAL_ERROR "Vendored LLVM contains no libLLVM*.a archives")
  endif()
  string(REPLACE ";" "," GROVE_VENDOR_LLVM_RESCAN_ITEMS "${GROVE_VENDOR_LLVM_ARCHIVES}")
  find_package(Threads REQUIRED)
  # LLVMConfig exports only platform/system libraries here. Grove links the
  # actual LLVM implementation strictly from the vendored archive group below.
  find_package(LLVM 22.1.6 EXACT CONFIG REQUIRED
    PATHS "${GROVE_VENDOR_LLVM_CMAKE_DIR}"
    NO_DEFAULT_PATH)
  message(STATUS "Grove LLVM: 22.1.6 (vendored static archives)")
  list(LENGTH GROVE_VENDOR_LLVM_ARCHIVES GROVE_VENDOR_LLVM_ARCHIVE_COUNT)
  message(STATUS "Grove LLVM archives: ${GROVE_VENDOR_LLVM_ARCHIVE_COUNT}")
  add_executable(gvc src/main.c ${GROVE_IR_SOURCES} ${GROVE_BACKEND_SOURCES} ${GROVE_DRIVER_SOURCES} ${GROVE_CLI_SOURCES} src/cli/gvc_cli.c)
  target_include_directories(gvc PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include" "${GROVE_VENDOR_LLVM_ROOT}/include" "${CMAKE_SOURCE_DIR}/fmt/include")
  target_compile_definitions(gvc PRIVATE _GNU_SOURCE)
  target_compile_options(gvc PRIVATE -Wall -Wextra -Wpedantic -Wno-unused-parameter)
  target_link_libraries(gvc PRIVATE
    grove_fmt grove_analysis
    "$<LINK_GROUP:RESCAN,${GROVE_VENDOR_LLVM_RESCAN_ITEMS}>"
    Threads::Threads ${CMAKE_DL_LIBS} m ${LLVM_SYSTEM_LIBS})
  set_property(TARGET gvc PROPERTY LINKER_LANGUAGE CXX)
  if(GROVE_PREFER_LLD)
    find_program(GROVE_LLD_EXECUTABLE NAMES ld.lld lld)
    if(GROVE_LLD_EXECUTABLE)
      target_link_options(gvc PRIVATE -fuse-ld=lld)
      message(STATUS "Grove linker: lld (${GROVE_LLD_EXECUTABLE})")
    endif()
  endif()
  set_target_properties(gvc PROPERTIES
  OUTPUT_NAME "gvc"
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
  install(TARGETS gvc RUNTIME DESTINATION "${GROVE_TARGET_BIN_REL}")
  install(CODE "file(MAKE_DIRECTORY \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}\")\nfile(REMOVE \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}/gvc\")\nfile(CREATE_LINK \"../${GROVE_RUNTIME_REL}/targets/${GROVE_TARGET}/bin/gvc\" \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}/gvc\" SYMBOLIC)\n")
endif()
