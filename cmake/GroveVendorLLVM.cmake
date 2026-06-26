file(GLOB GROVE_VENDOR_LLVM_CANDIDATES LIST_DIRECTORIES TRUE
  "${CMAKE_SOURCE_DIR}/vendor/LLVM-*")

set(GROVE_VENDOR_LLVM_DEFAULT "")
foreach(candidate IN LISTS GROVE_VENDOR_LLVM_CANDIDATES)
  if(EXISTS "${candidate}/lib/libLLVMCore.a")
    set(GROVE_VENDOR_LLVM_DEFAULT "${candidate}")
    break()
  endif()
endforeach()

set(GROVE_VENDOR_LLVM_ROOT "${GROVE_VENDOR_LLVM_DEFAULT}" CACHE PATH
  "Grove vendored static LLVM")
