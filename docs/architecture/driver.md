# Direct frontend

`grove` is the developer-facing direct-source frontend. It accepts explicit
`.gv` files, invokes `gvc`, formats source, presents inspection output, and
starts `grove server --stdio`.

It does not parse Grove source, resolve imports, infer types, or emit code.
That separation keeps command behavior and language behavior independently
testable. The frontend discovers its installed runtime from the executable
prefix and passes the validated runtime environment to the in-process language
server.
