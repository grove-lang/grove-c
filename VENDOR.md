# Vendored dependencies

Grove builds against one static LLVM SDK. The supported source layout is:

```text
vendor/
└── LLVM-22.1.6/
```

CMake discovers the SDK below `vendor/LLVM-*`. When a checkout contains more
than one valid SDK, select one explicitly:

```sh
cmake -S . -B build -DGROVE_VENDOR_LLVM_ROOT="$PWD/vendor/LLVM-22.1.6"
cmake --build build
```

The repository builds the compiler against this SDK rather than an arbitrary
system LLVM installation. Keep third-party source under `vendor/` isolated
from Grove-owned code, retain upstream license material, and validate the
layout with:

```sh
./ci/verify/vendored-llvm
```
