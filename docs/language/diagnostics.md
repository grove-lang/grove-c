# Diagnostics and warning policy

Grove reports diagnostics during semantic analysis. `grove lint`, `grove check`,
and the language server all execute the same analysis pipeline.

## `@[warn(...)]`

`@[warn(...)]` is lexical metadata. It may be attached to a declaration, a
statement, or a block. Its categories apply to that node and to nested semantic
scopes; they do not affect surrounding code.

```grove
fun decode() -> () {
    @[warn(unused, unreachable)] {
        var scratch: I32 = 0
        return
        var cleanup: I32 = 1
    }
}
```

Supported categories are:

- `unused` — unused local bindings and unused local declarations.
- `unreachable` — statements after a terminating control-flow path.
- `deprecated` — uses of declarations annotated with `@deprecated(...)`.
- `annotated` — declarations annotated with `@warning(...)`.
- `all` — every supported warning category.

Categories can be written together, across repeated attributes, or alongside
other compiler directives in one bracket group:

```grove
@[warn(unused, unreachable), warn(deprecated)]
fun generated_binding() -> () {}

@[abi("C"), warn(unused)]
extern {
    pub fun native_log(message: *U8) -> ()
}
```

A category name that is not part of the compiler’s warning registry is an
error. There is no silent fallback or project-wide suppression hidden behind
this attribute.

## Editor diagnostics

The Grove language server runs semantic diagnostics for every `didOpen` and
`didChange` buffer update. Diagnostics are calculated from open-buffer overlays,
so unsaved imports and their reverse importers are checked from the same source
snapshot shown in the editor.
