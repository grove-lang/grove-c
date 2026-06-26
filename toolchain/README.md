# Toolchains

A Grove runtime may contain more than one toolchain profile. Each profile owns
a core manifest describing its target, implicit prelude, explicit standard
library root, target artifacts, and cache root.

`DEFAULT.conf` selects the profile used when no explicit toolchain or manifest
is requested. The compiler validates the selected `CORE-MANIFEST.conf` on every
normal compilation; it does not hard-code an installed library location.
