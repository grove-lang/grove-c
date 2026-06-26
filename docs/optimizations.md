# Optimization and target emission

Grove lowers its IR through LLVM and asks LLVM to emit target assembly. The selected target pack
then invokes its declared assembler and linker directly. There is no external compiler-driver stage in the
object-emission or link path.

The target triple, assembler flags, CRT input, runtime archives, entry symbol, dynamic loader and
default libraries are declared in `targets/<target>/TARGET.conf`. The compiler reads that manifest;
it does not guess ABI paths or substitute toolchain programs.

For `x86_64-unknown-linux-gnu`, the target pack uses GNU `as` and GNU `ld`, with an explicit Grove CRT and
explicit runtime archive. Link-only flags are supplied using `--link-arg ARG`; `-lNAME`, `-LDIR`,
objects and archives are forwarded as direct linker inputs.
