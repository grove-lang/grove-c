#include "sema_internal.h"
#include <grove/analysis/directives.h>

static GroveAst *grove_sema_find_attr_in(const GroveVec *items, bool compiler_attr,
                                         const char *name) {
    for (size_t i = 0; items && i < items->len; ++i) {
        GroveAst *attr = items->items[i];
        if (attr && attr->kind == AST_ATTR && attr->is_compiler_attr == compiler_attr &&
            grove_str_eq_c(attr->name, name)) return attr;
    }
    return NULL;
}

GroveAst *grove_sema_find_attr(GroveAst *node, const char *name) {
    GroveAst *attr = grove_sema_find_attr_in(node ? &node->annotations : NULL, false, name);
    return attr ? attr : grove_sema_find_attr_in(node ? &node->children : NULL, false, name);
}

GroveAst *grove_sema_find_compiler_attr(GroveAst *node, const char *name) {
    GroveAst *attr = grove_sema_find_attr_in(node ? &node->annotations : NULL, true, name);
    return attr ? attr : grove_sema_find_attr_in(node ? &node->children : NULL, true, name);
}

GroveAst *grove_sema_find_compiler_attr_value(GroveAst *node, const char *name,
                                               const char *value) {
    if (!node || !value) return NULL;
    const GroveVec *lists[] = { &node->annotations, &node->children };
    for (size_t li = 0; li < sizeof(lists) / sizeof(lists[0]); ++li) {
        for (size_t i = 0; i < lists[li]->len; ++i) {
            GroveAst *attr = lists[li]->items[i];
            if (!attr || attr->kind != AST_ATTR || !attr->is_compiler_attr ||
                !grove_str_eq_c(attr->name, name)) continue;
            if (attr->extra.data && grove_str_eq_c(attr->extra, value)) return attr;
            for (size_t ai = 0; ai < attr->children.len; ++ai) {
                GroveAst *arg = attr->children.items[ai];
                if (arg && arg->kind == AST_NAME && !arg->name.data &&
                    arg->extra.data && grove_str_eq_c(arg->extra, value)) return attr;
            }
        }
    }
    return NULL;
}

GroveAst *grove_sema_find_attr_named_arg(GroveAst *attr, const char *name) {
    for (size_t i = 0; attr && i < attr->children.len; ++i) {
        GroveAst *arg = attr->children.items[i];
        if (arg && arg->kind == AST_NAME && grove_str_eq_c(arg->name, name)) return arg;
    }
    return NULL;
}

bool grove_sema_attr_is_intrinsic(GroveAst *fn, GroveStr *out_name) {
    GroveAst *a = grove_sema_find_compiler_attr(fn, "intrinsic");
    if (!a) return false;
    if (out_name) *out_name = a->extra;
    return true;
}

static bool grove_sema_known_compiler_attr(GroveStr s) {
    return s.data && grove_analysis_is_compiler_directive(s.data, s.len);
}

static bool grove_sema_metadata_conflicts_with_directive(GroveStr s) {
    return grove_sema_known_compiler_attr(s) ||
           grove_str_eq_c(s, "cold") || grove_str_eq_c(s, "hot") ||
           grove_str_eq_c(s, "inline") || grove_str_eq_c(s, "noinline") ||
           grove_str_eq_c(s, "section") || grove_str_eq_c(s, "used") ||
           grove_str_eq_c(s, "unsafe") || grove_str_eq_c(s, "packed") ||
           grove_str_eq_c(s, "align") || grove_str_eq_c(s, "transparent") ||
           grove_str_eq_c(s, "entry") || grove_str_eq_c(s, "test") ||
           grove_str_eq_c(s, "cfg");
}

const char *grove_sema_decl_kind_for_annotation(GroveAst *n) {
    if (!n) return "declaration";
    switch (n->kind) {
        case AST_FUNCTION: return "function";
        case AST_STRUCT: return "struct";
        case AST_DATA: return "data";
        case AST_ENUM: return "enum";
        case AST_TYPE_SIGNATURE: return "type signature";
        case AST_VARIANT: return "enum variant";
        case AST_TRAIT: return "trait";
        case AST_TRAIT_IMPL: return "trait implementation";
        case AST_MACRO: return "macro";
        case AST_BLOCK: return "block";
        case AST_VAR: return "binding";
        case AST_IF: return "if statement";
        case AST_COMPTIME_IF: return "if! statement";
        case AST_FOR: return "for statement";
        case AST_MATCH: return "match statement";
        case AST_WHEN: return "when statement";
        default: return "statement";
    }
}

static uint32_t grove_sema_annotation_target(const GroveAst *node) {
    if (!node) return GROVE_DIRECTIVE_TARGET_NONE;
    switch (node->kind) {
        case AST_FUNCTION:
        case AST_UNIT_FN:
            return GROVE_DIRECTIVE_TARGET_FUNCTION;
        case AST_MACRO:
            return GROVE_DIRECTIVE_TARGET_MACRO;
        case AST_TRAIT:
            return GROVE_DIRECTIVE_TARGET_TRAIT;
        case AST_STRUCT:
        case AST_DATA:
        case AST_ENUM:
        case AST_TYPE_SIGNATURE:
        case AST_TRAIT_IMPL:
        case AST_FIELD:
        case AST_VARIANT:
            return GROVE_DIRECTIVE_TARGET_TYPE;
        default:
            return GROVE_DIRECTIVE_TARGET_LEXICAL;
    }
}

static bool grove_sema_directive_accepts_target(GroveCompiler *c, GroveAst *node,
                                                 GroveAst *attr,
                                                 const GroveCompilerDirective *directive) {
    uint32_t target = grove_sema_annotation_target(node);
    if (directive && (directive->targets & target) != 0) return true;
    grove_diag(c, GROVE_DIAG_ERROR, "E270", attr->span,
               "place this compiler directive on a supported target",
               "@[%.*s(...)] cannot decorate %s",
               (int)attr->name.len, attr->name.data,
               grove_sema_decl_kind_for_annotation(node));
    return false;
}

static bool grove_sema_protocol_arg(GroveCompiler *c, GroveAst *attr,
                                    const char *name, GroveAst **out) {
    GroveAst *arg = grove_sema_find_attr_named_arg(attr, name);
    if (!arg || !arg->extra.data) {
        grove_diag(c, GROVE_DIAG_ERROR, "E270", attr->span,
                   "declare every required protocol role explicitly",
                   "@[protocol(\"%.*s\", ...)] is missing `%s = ...`",
                   (int)attr->extra.len, attr->extra.data, name);
        return false;
    }
    if (out) *out = arg;
    return true;
}

static void grove_sema_validate_protocol_attr(GroveCompiler *c, GroveAst *a) {
    if (!a->extra.data) {
        grove_diag(c, GROVE_DIAG_ERROR, "E271", a->span,
                   "name the protocol, for example @[protocol(\"try\", ...)]",
                   "@[protocol(...)] requires one positional protocol name");
        return;
    }
    if (grove_str_eq_c(a->extra, "try")) {
        GroveAst *branch = NULL, *flow = NULL, *break_variant = NULL;
        GroveAst *continue_variant = NULL, *residual = NULL, *from = NULL;
        bool valid = grove_sema_protocol_arg(c, a, "branch", &branch) &&
                     grove_sema_protocol_arg(c, a, "flow", &flow) &&
                     grove_sema_protocol_arg(c, a, "failure", &break_variant) &&
                     grove_sema_protocol_arg(c, a, "success", &continue_variant) &&
                     grove_sema_protocol_arg(c, a, "residual", &residual) &&
                     grove_sema_protocol_arg(c, a, "from", &from);
        if (!valid) return;
        (void)branch; (void)flow; (void)break_variant; (void)continue_variant;
        (void)residual; (void)from;
        return;
    }
    grove_diag(c, GROVE_DIAG_ERROR, "E270", a->span,
               "compiler protocol contracts are a closed registry",
               "unknown protocol '%.*s'", (int)a->extra.len, a->extra.data);
}

static bool grove_sema_warn_category_valid(GroveStr category) {
    return category.data &&
           grove_analysis_warning_category_mask(category.data, category.len) != GROVE_WARNING_NONE;
}

static void grove_sema_validate_warn_attr(GroveCompiler *c, GroveAst *a) {
    if (!a->extra.data) {
        grove_diag(c, GROVE_DIAG_ERROR, "E271", a->span,
                   "select one or more warning categories, for example @[warn(unused)]",
                   "@[warn(...)] requires at least one warning category");
        return;
    }
    GroveStr categories[64];
    size_t count = 0;
    categories[count++] = a->extra;
    for (size_t i = 0; i < a->children.len && count < 64; ++i) {
        GroveAst *arg = a->children.items[i];
        if (arg && arg->kind == AST_NAME && !arg->name.data && arg->extra.data)
            categories[count++] = arg->extra;
    }
    for (size_t i = 0; i < count; ++i) {
        if (grove_sema_warn_category_valid(categories[i])) continue;
        grove_diag(c, GROVE_DIAG_ERROR, "E270", a->span,
                   "valid warning categories are unused, unreachable, deprecated, annotated, and all",
                   "unknown warning category '%.*s'", (int)categories[i].len, categories[i].data);
    }
}

static void grove_sema_validate_compiler_attr(GroveCompiler *c, GroveAst *n,
                                              GroveAst *a) {
    const GroveCompilerDirective *directive = NULL;
    if (a && a->name.data)
        directive = grove_analysis_find_compiler_directive(a->name.data, a->name.len);
    if (!directive) {
        grove_diag(c, GROVE_DIAG_ERROR, "E269", a->span,
                   "compiler directives are a closed registry; use @name(...) for ordinary metadata",
                   "unknown compiler directive '@[%.*s(...)]'", (int)a->name.len, a->name.data);
        return;
    }
    if (!grove_sema_directive_accepts_target(c, n, a, directive)) return;
    if (grove_str_eq_c(a->name, "protocol")) {
        grove_sema_validate_protocol_attr(c, a);
        return;
    }
    if (grove_str_eq_c(a->name, "warn")) {
        grove_sema_validate_warn_attr(c, a);
        return;
    }
    if (!a->extra.data) {
        grove_diag(c, GROVE_DIAG_ERROR, "E271", a->span,
                   "compiler directives use an explicit argument, for example @[intrinsic(\"grove.syscall1\")] or @[abi(\"C\")]",
                   "@[%.*s(...)] requires one argument", (int)a->name.len, a->name.data);
        return;
    }

    if (grove_str_eq_c(a->name, "intrinsic")) {
        return;
    }

    if (grove_str_eq_c(a->name, "macro_intrinsic")) {
        return;
    }

    if (grove_str_eq_c(a->name, "abi")) {
        if (!(grove_str_eq_c(a->extra, "C") || grove_str_eq_c(a->extra, "Grove"))) {
            grove_diag(c, GROVE_DIAG_ERROR, "E250", a->span,
                       "valid ABI names are \"C\" and \"Grove\"",
                       "unknown ABI '%.*s'", (int)a->extra.len, a->extra.data);
            return;
        }
        if (!(n->is_extern || n->is_export)) {
            grove_diag(c, GROVE_DIAG_ERROR, "E250", a->span,
                       "ABI selection belongs on an extern or export boundary",
                       "@[abi(...)] on an internal Grove function has no ABI boundary");
            return;
        }
        n->abi = a->extra;
        return;
    }

    if (grove_str_eq_c(a->name, "link_name")) {
        if (!(n->is_extern || n->is_export)) {
            grove_diag(c, GROVE_DIAG_ERROR, "E270", a->span,
                       "link-name selection belongs on an extern or export boundary",
                       "@[link_name(...)] on an internal function has no linker boundary");
        }
    }
}

void grove_sema_validate_decl_annotations(GroveCompiler *c, GroveAst *n) {
    if (!c || !n || n->annotations_validated) return;
    n->annotations_validated = true;
    const GroveVec *lists[] = { &n->annotations, &n->children };
    for (size_t li = 0; li < sizeof(lists) / sizeof(lists[0]); ++li) {
        for (size_t i = 0; i < lists[li]->len; ++i) {
            GroveAst *a = lists[li]->items[i];
            if (!a || a->kind != AST_ATTR) continue;
            if (a->is_compiler_attr) {
                grove_sema_validate_compiler_attr(c, n, a);
                continue;
            }
            if (grove_sema_metadata_conflicts_with_directive(a->name)) {
                grove_diag(c, GROVE_DIAG_ERROR, "E269", a->span,
                           "compiler directives require brackets, for example @[intrinsic(\"grove.syscall1\")] or @[protocol(\"try\", ...)]",
                           "@%.*s is metadata, not a compiler directive", (int)a->name.len, a->name.data);
            }
        }
    }
}

uint32_t grove_sema_warning_mask_for_node(const GroveAst *node) {
    if (!node) return GROVE_WARNING_NONE;
    uint32_t mask = GROVE_WARNING_NONE;
    const GroveVec *lists[] = { &node->annotations, &node->children };
    for (size_t li = 0; li < sizeof(lists) / sizeof(lists[0]); ++li) {
        for (size_t i = 0; i < lists[li]->len; ++i) {
            GroveAst *attr = lists[li]->items[i];
            if (!attr || attr->kind != AST_ATTR || !attr->is_compiler_attr ||
                !grove_str_eq_c(attr->name, "warn")) continue;
            if (attr->extra.data)
                mask |= grove_analysis_warning_category_mask(attr->extra.data, attr->extra.len);
            for (size_t ai = 0; ai < attr->children.len; ++ai) {
                GroveAst *arg = attr->children.items[ai];
                if (arg && arg->kind == AST_NAME && !arg->name.data && arg->extra.data)
                    mask |= grove_analysis_warning_category_mask(arg->extra.data, arg->extra.len);
            }
        }
    }
    return mask;
}

bool grove_sema_warning_is_suppressed(const Scope *scope, uint32_t category) {
    return scope && (scope->warning_suppression & category) != 0;
}

static GroveAst *grove_sema_find_metadata(GroveAst *decl, const char *name) {
    return grove_sema_find_attr(decl, name);
}

void grove_sema_emit_decl_use_annotations(Scope *scope, GroveAst *decl, GroveSpan use_span) {
    GroveAst *dep = grove_sema_find_metadata(decl, "deprecated");
    if (dep && !grove_sema_warning_is_suppressed(scope, GROVE_WARNING_DEPRECATED)) {
        const char *msg = dep->extra.data ? dep->extra.data : "declaration is deprecated";
        grove_diag(scope->c, GROVE_DIAG_WARNING, "W301", use_span,
                   "this declaration carries deprecation metadata", "%s", msg);
    }
    GroveAst *warn = grove_sema_find_metadata(decl, "warning");
    if (warn && !grove_sema_warning_is_suppressed(scope, GROVE_WARNING_ANNOTATED)) {
        const char *msg = warn->extra.data ? warn->extra.data : "annotated warning";
        grove_diag(scope->c, GROVE_DIAG_WARNING, "W302", use_span,
                   "this warning was emitted by @warning metadata", "%s", msg);
    }
    GroveAst *note = grove_sema_find_metadata(decl, "note");
    if (note) {
        const char *msg = note->extra.data ? note->extra.data : "annotated note";
        grove_diag(scope->c, GROVE_DIAG_NOTE, "N303", use_span,
                   "metadata note from declaration", "%s", msg);
    }
}

bool grove_sema_valid_intrinsic(GroveStr s) {
    return grove_str_eq_c(s, "grove.syscall0") || grove_str_eq_c(s, "grove.syscall1") || grove_str_eq_c(s, "grove.syscall2") || grove_str_eq_c(s, "grove.syscall3") || grove_str_eq_c(s, "grove.syscall4") || grove_str_eq_c(s, "grove.syscall5") || grove_str_eq_c(s, "grove.syscall6") || grove_str_eq_c(s, "grove.mem.malloc") || grove_str_eq_c(s, "grove.mem.free") || grove_str_eq_c(s, "grove.mem.realloc") || grove_str_eq_c(s, "grove.mem.memcpy") || grove_str_eq_c(s, "grove.mem.memmove") || grove_str_eq_c(s, "grove.mem.memset") || grove_str_eq_c(s, "grove.mem.memcmp") || grove_str_eq_c(s, "grove.aggregate.recurse") || grove_str_eq_c(s, "grove.type.id") || grove_str_eq_c(s, "grove.type.name") || grove_str_eq_c(s, "grove.type.size");
}

void grove_sema_seed_core_prelude(Scope *top) {
    GroveCompiler *c = top->c;
    GroveAst *prelude = c->core_prelude;
    if (prelude) {
        for (size_t i = 0; i < prelude->children.len; ++i) {
            GroveAst *u = prelude->children.items[i];
            if (u->kind != AST_USE) continue;
            grove_sema_define_use_import(top, u);
        }
    }
}
