# The target pack owns every artifact that gvc must pass to the system tools.
# The compiler never reconstructs these paths from host conventions.
find_program(GROVE_TARGET_AS_EXECUTABLE NAMES as REQUIRED)
find_program(GROVE_TARGET_GCC_EXECUTABLE NAMES gcc REQUIRED)
# This runs only while assembling the target pack. gvc itself never calls a
# final link step: the installed pack contains the exact runtime archive that
# direct ld needs for compiler-generated 128-bit helpers.
execute_process(
  COMMAND "${GROVE_TARGET_GCC_EXECUTABLE}" -print-libgcc-file-name
  OUTPUT_VARIABLE GROVE_TARGET_LIBGCC_SOURCE
  OUTPUT_STRIP_TRAILING_WHITESPACE
  RESULT_VARIABLE GROVE_TARGET_LIBGCC_STATUS)
if(NOT GROVE_TARGET_LIBGCC_STATUS EQUAL 0 OR NOT EXISTS "${GROVE_TARGET_LIBGCC_SOURCE}")
  message(FATAL_ERROR "The selected x86_64-unknown-linux-gnu target pack needs GCC's static libgcc archive during installation.")
endif()

set(GROVE_TARGET_CRT_OBJECT "${CMAKE_CURRENT_BINARY_DIR}/crt/start.o")
set(GROVE_TARGET_RUNTIME_ARCHIVE "${CMAKE_CURRENT_BINARY_DIR}/lib/libgcc.a")
add_custom_command(
  OUTPUT "${GROVE_TARGET_CRT_OBJECT}" "${GROVE_TARGET_RUNTIME_ARCHIVE}"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/crt"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/lib"
  COMMAND "${GROVE_TARGET_AS_EXECUTABLE}" --64 -o "${GROVE_TARGET_CRT_OBJECT}" "${CMAKE_CURRENT_SOURCE_DIR}/crt/start.S"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${GROVE_TARGET_LIBGCC_SOURCE}" "${GROVE_TARGET_RUNTIME_ARCHIVE}"
  DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/crt/start.S" "${GROVE_TARGET_LIBGCC_SOURCE}"
  VERBATIM)
add_custom_target(grove_target_runtime ALL DEPENDS "${GROVE_TARGET_CRT_OBJECT}" "${GROVE_TARGET_RUNTIME_ARCHIVE}")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/TARGET.conf" DESTINATION "${GROVE_TARGET_REL}")
install(FILES "${GROVE_TARGET_CRT_OBJECT}" DESTINATION "${GROVE_TARGET_REL}/crt")
install(FILES "${GROVE_TARGET_RUNTIME_ARCHIVE}" DESTINATION "${GROVE_TARGET_REL}/lib")
