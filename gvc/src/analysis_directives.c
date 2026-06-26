#include <grove/analysis/directives.h>

#include <string.h>

static const GroveCompilerDirective GROVE_COMPILER_DIRECTIVES[] = {
    {
        .name = "protocol",
        .detail = "compiler protocol contract",
        .documentation = "Defines a compiler-consumed protocol contract on a trait. "
                         "Use named roles so the compiler never infers behavior from public names.",
        .snippet = "protocol(\"${1:name}\", branch = ${2:branch}, flow = ${3:ControlFlow}, failure = ${4:Break}, success = ${5:Continue}, residual = ${6:FromResidual}, from = ${7:from_residual})",
        .targets = GROVE_DIRECTIVE_TARGET_TRAIT,
    },
    {
        .name = "intrinsic",
        .detail = "compiler intrinsic binding",
        .documentation = "Binds a bodyless function to a compiler intrinsic.",
        .snippet = "intrinsic(\"${1:grove.intrinsic}\")",
        .targets = GROVE_DIRECTIVE_TARGET_FUNCTION,
    },
    {
        .name = "macro_intrinsic",
        .detail = "compiler macro intrinsic binding",
        .documentation = "Binds a bodyless macro declaration to a compiler macro intrinsic.",
        .snippet = "macro_intrinsic(\"${1:grove.macro}\")",
        .targets = GROVE_DIRECTIVE_TARGET_MACRO,
    },
    {
        .name = "abi",
        .detail = "foreign ABI boundary",
        .documentation = "Selects the ABI of an extern or export function.",
        .snippet = "abi(\"${1|C,Grove|}\")",
        .targets = GROVE_DIRECTIVE_TARGET_FUNCTION,
    },
    {
        .name = "warn",
        .detail = "diagnostic policy",
        .documentation = "Suppresses selected compiler warning categories for the annotated declaration, lexical block, or statement. "
                         "Categories are unused, unreachable, deprecated, annotated, and all.",
        .snippet = "warn(${1|unused,unreachable,deprecated,annotated,all|})",
        .targets = GROVE_DIRECTIVE_TARGET_ANY,
        .allow_multiple_positional = true,
    },
    {
        .name = "link_name",
        .detail = "foreign linker symbol",
        .documentation = "Selects the linker-visible name of an extern or export function.",
        .snippet = "link_name(\"${1:symbol_name}\")",
        .targets = GROVE_DIRECTIVE_TARGET_FUNCTION,
    },
};

const GroveCompilerDirective *grove_analysis_compiler_directives(size_t *len) {
    if (len) *len = sizeof(GROVE_COMPILER_DIRECTIVES) / sizeof(GROVE_COMPILER_DIRECTIVES[0]);
    return GROVE_COMPILER_DIRECTIVES;
}

static const char *const GROVE_BUILTIN_TYPE_NAMES[] = {
    "Bool",
    "I8", "I16", "I32", "I64", "I128",
    "U8", "U16", "U32", "U64", "U128", "USize",
    "F8", "F16", "F32", "F64", "F128",
    "()",
};

const char *const *grove_analysis_builtin_type_names(size_t *len) {
    if (len) *len = sizeof(GROVE_BUILTIN_TYPE_NAMES) / sizeof(GROVE_BUILTIN_TYPE_NAMES[0]);
    return GROVE_BUILTIN_TYPE_NAMES;
}

const GroveCompilerDirective *grove_analysis_find_compiler_directive(const char *name, size_t len) {
    if (!name) return NULL;
    size_t count = 0;
    const GroveCompilerDirective *directives = grove_analysis_compiler_directives(&count);
    for (size_t i = 0; i < count; ++i) {
        size_t candidate_len = strlen(directives[i].name);
        if (candidate_len == len && memcmp(directives[i].name, name, len) == 0) return &directives[i];
    }
    return NULL;
}

bool grove_analysis_is_compiler_directive(const char *name, size_t len) {
    return grove_analysis_find_compiler_directive(name, len) != NULL;
}

uint32_t grove_analysis_warning_category_mask(const char *name, size_t len) {
    if (!name) return GROVE_WARNING_NONE;
    struct Entry { const char *name; uint32_t mask; };
    static const struct Entry categories[] = {
        { "unused", GROVE_WARNING_UNUSED },
        { "unreachable", GROVE_WARNING_UNREACHABLE },
        { "deprecated", GROVE_WARNING_DEPRECATED },
        { "annotated", GROVE_WARNING_ANNOTATED },
        { "all", GROVE_WARNING_ALL },
    };
    for (size_t i = 0; i < sizeof(categories) / sizeof(categories[0]); ++i) {
        size_t candidate_len = strlen(categories[i].name);
        if (candidate_len == len && memcmp(categories[i].name, name, len) == 0)
            return categories[i].mask;
    }
    return GROVE_WARNING_NONE;
}
