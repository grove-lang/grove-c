set(GROVE_RELEASE_VERSION "1.0.0 Beta")

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
  set(CMAKE_INSTALL_PREFIX "/usr" CACHE PATH "Install prefix" FORCE)
endif()

option(GROVE_BUILD_GVC "Build the LLVM-backed raw compiler" ON)
option(GROVE_BUILD_SERVER "Build the Language Server Protocol endpoint" ON)
option(GROVE_PREFER_LLD "Prefer lld for Grove's static LLVM link when available" ON)
option(GROVE_RECONFIGURE_ON_BUILD "Allow the native build generator to re-run CMake when CMake inputs change" ON)

# Source-owned build commands configure CMake before each build.  For that
# controlled path, generator-side regeneration is unnecessary and can form a
# timestamp feedback loop after archive extraction. Direct CMake workflows
# retain regeneration by default.
if(NOT GROVE_RECONFIGURE_ON_BUILD)
  set(CMAKE_SUPPRESS_REGENERATION ON)
endif()

set(GROVE_TARGET "x86_64-unknown-linux-gnu" CACHE STRING "Installed Grove target subtree")
set(GROVE_TOOLCHAIN_DEFAULT "x86_64-unknown-linux-gnu" CACHE STRING "Default installed Grove toolchain profile")
set(GROVE_RUNTIME_REL "lib/grove")
set(GROVE_TOOLCHAIN_REL "${GROVE_RUNTIME_REL}/toolchain")
set(GROVE_TARGET_REL "${GROVE_RUNTIME_REL}/targets/${GROVE_TARGET}")
set(GROVE_TARGET_BIN_REL "${GROVE_TARGET_REL}/bin")
