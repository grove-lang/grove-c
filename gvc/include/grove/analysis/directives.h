#ifndef GROVE_ANALYSIS_DIRECTIVES_H
#define GROVE_ANALYSIS_DIRECTIVES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Warning categories are one compiler registry shared by semantic analysis,
 * the CLI checker and the language server.  A source attribute never maps
 * directly to warning codes; codes remain an implementation detail. */
typedef enum GroveWarningCategory {
    GROVE_WARNING_NONE        = 0u,
    GROVE_WARNING_UNUSED      = 1u << 0,
    GROVE_WARNING_UNREACHABLE = 1u << 1,
    GROVE_WARNING_DEPRECATED  = 1u << 2,
    GROVE_WARNING_ANNOTATED   = 1u << 3,
    GROVE_WARNING_ALL = GROVE_WARNING_UNUSED | GROVE_WARNING_UNREACHABLE |
                        GROVE_WARNING_DEPRECATED | GROVE_WARNING_ANNOTATED,
} GroveWarningCategory;

/* A directive declares its legal targets in the same registry that powers
 * parsing, semantic validation, and editor completion. This keeps attribute
 * grouping syntax generic: the parser never has to know which directive is
 * being applied to a lexical block or a declaration. */
typedef enum GroveDirectiveTarget {
    GROVE_DIRECTIVE_TARGET_NONE     = 0u,
    GROVE_DIRECTIVE_TARGET_FUNCTION = 1u << 0,
    GROVE_DIRECTIVE_TARGET_MACRO    = 1u << 1,
    GROVE_DIRECTIVE_TARGET_TRAIT    = 1u << 2,
    GROVE_DIRECTIVE_TARGET_TYPE     = 1u << 3,
    GROVE_DIRECTIVE_TARGET_LEXICAL  = 1u << 4,
    GROVE_DIRECTIVE_TARGET_ANY = GROVE_DIRECTIVE_TARGET_FUNCTION |
                                 GROVE_DIRECTIVE_TARGET_MACRO |
                                 GROVE_DIRECTIVE_TARGET_TRAIT |
                                 GROVE_DIRECTIVE_TARGET_TYPE |
                                 GROVE_DIRECTIVE_TARGET_LEXICAL,
} GroveDirectiveTarget;

typedef struct GroveCompilerDirective {
    const char *name;
    const char *detail;
    const char *documentation;
    /* Directive body used after `@[`; it is an LSP snippet owned by the
       compiler contract rather than duplicated by an editor client. */
    const char *snippet;
    /* Legal AST target classes. `warn` deliberately includes lexical scopes,
       so `@[warn(...)] { ... }` and declaration annotations share one path. */
    uint32_t targets;
    /* Whether the directive accepts a positional category list. The parser
       consults this registry instead of spelling-specific branches. */
    bool allow_multiple_positional;
} GroveCompilerDirective;

/* Returns the exact directive registry accepted by the compiler. */
const GroveCompilerDirective *grove_analysis_compiler_directives(size_t *len);

/* Looks up one compiler directive by the same closed registry used by the
 * parser, semantic checker and editor completion. */
const GroveCompilerDirective *grove_analysis_find_compiler_directive(const char *name, size_t len);

/* Returns primitive spellings accepted by the parser. Tooling queries this
 * instead of maintaining a second built-in type list. */
const char *const *grove_analysis_builtin_type_names(size_t *len);

/* Performs the same closed-registry membership check used by semantic
 * validation. `name` does not need to be NUL terminated. */
bool grove_analysis_is_compiler_directive(const char *name, size_t len);

/* Returns the category mask named by a @[warn(...)] argument, or
 * GROVE_WARNING_NONE for an unknown category. `all` resolves to every
 * category supported by this compiler release. */
uint32_t grove_analysis_warning_category_mask(const char *name, size_t len);

#endif
