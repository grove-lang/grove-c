# Target backends

This directory is the ABI boundary selected by the active target pack. Public
`core` and `std` modules use these components for platform work; they do not
import syscall tables, Linux constants, libc declarations, or compiler memory
intrinsics directly.

- `streams.gv` owns descriptor I/O, standard streams, partial writes and exit.
- `filesystem.gv` owns pathname encoding, descriptor operations and open policy.
- `virtual_memory.gv` owns mapped allocation and release.
- `allocator.gv` owns compiler heap intrinsics.
- `clock.gv` and `entropy.gv` own host time and entropy collection.
- `scheduler.gv` owns sleep/yield retry policy.
- `posix_host.gv` owns the POSIX ABI used by environment, process and task code.

A new target provides the same component contracts from its own target-selected
implementation. Public APIs remain platform-neutral.
