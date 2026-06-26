#include "lower_internal.h"

#include <stdio.h>

/* Declarative macro expansion has no runtime representation for macro
   arguments. Rules match parsed AST fragments, clone source at the call site,
   and hand ordinary Grove AST to semantic analysis. */

typedef struct GroveMacroBinding {
    GroveStr name;
    GroveStr fragment;
    GroveVec values; /* GroveAst* in invocation order */
} GroveMacroBinding;

typedef struct GroveMacroBindings {
    GroveVec entries; /* GroveMacroBinding* */
} GroveMacroBindings;

typedef struct GroveMacroHit {
    GroveAst *decl;
    GroveAst *module;
    GroveAst *owner;
    GroveType *owner_actual;
} GroveMacroHit;

typedef struct GroveMacroCloneCtx {
    GroveCompiler *compiler;
    GroveAst *definition_module;
    GroveAst *definition_macro;
    GroveAst *member_owner;
    GroveType *member_actual;
    GroveMacroBindings *bindings;
    unsigned expansion_id;
    size_t repeat_index;
    GroveSpan invocation_span;
} GroveMacroCloneCtx;

static unsigned grove_macro_expansion_serial = 1;
static const unsigned GROVE_MACRO_EXPANSION_LIMIT = 256;
#define GROVE_MACRO_NO_REPEAT ((size_t)-1)

static GroveAst *macro_clone_node(GroveMacroCloneCtx *ctx, const GroveAst *node, bool definition_site);
static void macro_clone_template_statement_into(GroveMacroCloneCtx *ctx, const GroveAst *item,
                                                GroveVec *out, bool definition_site);

static size_t macro_owner_generic_index(const GroveAst *owner, GroveStr name) {
    size_t index = 0;
    for (size_t i = 0; owner && i < owner->children.len; ++i) {
        GroveAst *item = owner->children.items[i];
        if (!item || item->kind != AST_PARAM || !item->is_const || item->is_capture) continue;
        if (grove_str_eq(item->name, name)) return index;
        index++;
    }
    return GROVE_MACRO_NO_REPEAT;
}

/* Types are cloned structurally with the macro expansion. Associated macro
   templates are declared in a generic type body, so their owner parameters
   are substituted from the explicit receiver of Type:macro(...). This keeps
   prelude vec(...) generic without any Vec-specific compiler path. */
static GroveType *macro_clone_type(GroveMacroCloneCtx *ctx, const GroveType *t) {
    if (!t) return NULL;
    if ((t->kind == TYPE_NAMED || t->kind == TYPE_GENERIC) &&
        ctx->member_owner && ctx->member_actual) {
        size_t index = macro_owner_generic_index(ctx->member_owner, t->name);
        if (index != GROVE_MACRO_NO_REPEAT && index < ctx->member_actual->args.len)
            return macro_clone_type(ctx, ctx->member_actual->args.items[index]);
    }
    GroveType *r = grove_type(ctx->compiler, t->kind, (GroveSpan){0});
    r->name = t->name;
    r->decl = t->decl;
    r->length = t->length;
    r->length_expr = macro_clone_node(ctx, t->length_expr, true);
    r->elem = macro_clone_type(ctx, t->elem);
    for (size_t i = 0; i < t->args.len; ++i)
        grove_vec_push(&r->args, macro_clone_type(ctx, t->args.items[i]));
    return r;
}

static GroveAst *macro_clone_plain(GroveMacroCloneCtx *ctx, const GroveAst *node);

static GroveStr macro_import_local_name(GroveStr path) {
    size_t start = 0;
    for (size_t i = 0; i < path.len; ++i) if (path.data[i] == ':') start = i + 1;
    return (GroveStr){ path.data + start, path.len - start };
}

static bool macro_module_matches_import(const GroveAst *module, GroveStr import_path) {
    if (!module || !module->name.data || !import_path.data) return false;
    size_t ml = strlen(module->name.data);
    if (memchr(import_path.data, '/', import_path.len)) {
        return ml >= import_path.len && memcmp(module->name.data + ml - import_path.len,
                                               import_path.data, import_path.len) == 0;
    }
    size_t rl = import_path.len + 3;
    char *rel = malloc(rl + 1);
    if (!rel) abort();
    for (size_t i = 0; i < import_path.len; ++i) rel[i] = import_path.data[i] == ':' ? '/' : import_path.data[i];
    memcpy(rel + import_path.len, ".gv", 3);
    rel[rl] = 0;
    bool ok = ml >= rl && memcmp(module->name.data + ml - rl, rel, rl) == 0;
    free(rel);
    return ok;
}

static GroveStr macro_resolve_namespace_alias(GroveCompiler *c, GroveAst *module, GroveStr alias) {
    GroveAst *lists[2] = { module, c ? c->core_prelude : NULL };
    for (size_t li = 0; li < 2; ++li) {
        GroveAst *m = lists[li];
        for (size_t i = 0; m && i < m->children.len; ++i) {
            GroveAst *u = m->children.items[i];
            if (u && u->kind == AST_USE && grove_str_eq(macro_import_local_name(u->name), alias))
                return u->extra.data ? u->extra : u->name;
        }
    }
    return (GroveStr){0};
}

/* Struct/enum methods are flattened into the module declaration list for
   shared lowering and code generation, but they are not module runtime
   symbols. A declarative macro named `result` may coexist with
   `struct Sumfy { fun result(...) }` because their lookup paths are distinct. */
static bool macro_is_inherent_member(const GroveAst *node) {
    if (!node || node->kind != AST_FUNCTION) return false;
    const GroveAst *owner = node->receiver_decl ? node->receiver_decl : node->c;
    return owner && (owner->kind == AST_STRUCT || owner->kind == AST_DATA ||
                     owner->kind == AST_ENUM);
}

static bool macro_module_has_runtime_symbol(const GroveAst *module, GroveStr name) {
    for (size_t i = 0; module && i < module->children.len; ++i) {
        GroveAst *n = module->children.items[i];
        if (!n || !grove_str_eq(n->name, name)) continue;
        if ((n->kind == AST_FUNCTION && !macro_is_inherent_member(n)) || n->kind == AST_STRUCT || n->kind == AST_DATA ||
            n->kind == AST_ENUM || n->kind == AST_VAR) return true;
    }
    return false;
}

static bool macro_member_has_runtime_symbol(const GroveAst *owner, GroveStr name) {
    for (size_t i = 0; owner && i < owner->children.len; ++i) {
        GroveAst *n = owner->children.items[i];
        if (n && n->kind == AST_FUNCTION && grove_str_eq(n->name, name)) return true;
    }
    return false;
}

static bool macro_module_has_definition_symbol(const GroveAst *module, GroveStr name) {
    if (macro_module_has_runtime_symbol(module, name)) return true;
    for (size_t i = 0; module && i < module->children.len; ++i) {
        GroveAst *n = module->children.items[i];
        if (n && n->kind == AST_MACRO && grove_str_eq(n->name, name)) return true;
    }
    return false;
}

static GroveStr macro_call_name(const GroveAst *call) {
    if (!call || call->kind != AST_CALL || !call->a) return (GroveStr){0};
    if (call->a->kind == AST_NAME || call->a->kind == AST_FIELD_ACCESS || call->a->kind == AST_STATIC_ACCESS)
        return call->a->name;
    return (GroveStr){0};
}

static bool macro_use_imports_symbol(const GroveAst *use, GroveStr symbol) {
    if (!use || use->kind != AST_USE) return false;
    if (use->macro) return true; /* wildcard use path.* */
    /* Module resolution repurposes AST_USE.flag for its own symbol-import
       bookkeeping, so selective imports are identified by their retained
       item list rather than that transient flag. */
    for (size_t i = 0; i < use->children.len; ++i) {
        GroveAst *n = use->children.items[i];
        if (n && grove_str_eq(n->name, symbol)) return true;
    }
    return false;
}

static GroveType *macro_static_receiver_type(GroveCompiler *c, GroveAst *base) {
    if (!base) return NULL;
    if (base->kind == AST_NAME) {
        if (base->type && (base->type->kind == TYPE_NAMED || base->type->kind == TYPE_GENERIC)) return base->type;
        GroveType *type = grove_type(c, TYPE_NAMED, base->span);
        type->name = base->name;
        return type;
    }
    return NULL;
}

static GroveMacroHit macro_find_associated(GroveCompiler *c, GroveAst *caller, GroveAst *call) {
    GroveMacroHit hit = {0};
    if (!call || !call->a || call->a->kind != AST_STATIC_ACCESS) return hit;
    GroveAst *access = call->a;
    /* A namespace alias is a module macro path (fmt:format_args). A concrete
       type base is an associated macro path (Vec<String>:from). */
    if (access->a && access->a->kind == AST_NAME &&
        macro_resolve_namespace_alias(c, caller, access->a->name).data) return hit;
    GroveType *actual = macro_static_receiver_type(c, access->a);
    if (!actual || !actual->name.data) return hit;
    for (size_t mi = 0; mi < c->modules.len; ++mi) {
        GroveAst *module = c->modules.items[mi];
        for (size_t oi = 0; module && oi < module->children.len; ++oi) {
            GroveAst *owner = module->children.items[oi];
            if (!owner || owner->kind != AST_STRUCT || !grove_str_eq(owner->name, actual->name)) continue;
            for (size_t i = 0; i < owner->children.len; ++i) {
                GroveAst *candidate = owner->children.items[i];
                if (!candidate || candidate->kind != AST_MACRO || !grove_str_eq(candidate->name, access->name)) continue;
                if (module != caller && !candidate->is_pub) continue;
                if (macro_member_has_runtime_symbol(owner, candidate->name)) {
                    grove_diag(c, GROVE_DIAG_ERROR, "E260", candidate->span,
                               "an associated macro and runtime method cannot share one path",
                               "associated macro '%.*s:%.*s' conflicts with a method",
                               (int)owner->name.len, owner->name.data,
                               (int)candidate->name.len, candidate->name.data);
                    return (GroveMacroHit){0};
                }
                if (hit.decl) {
                    grove_diag(c, GROVE_DIAG_ERROR, "E260", candidate->span,
                               "make one associated macro visible for this call",
                               "ambiguous associated macro '%.*s:%.*s'",
                               (int)owner->name.len, owner->name.data,
                               (int)candidate->name.len, candidate->name.data);
                    return (GroveMacroHit){0};
                }
                hit.decl = candidate;
                hit.module = module;
                hit.owner = owner;
                hit.owner_actual = actual;
            }
        }
    }
    return hit;
}

static GroveMacroHit macro_find_lexical(GroveMacroScope *scope, GroveStr name) {
    for (GroveMacroScope *it = scope; it; it = it->parent) {
        for (size_t i = it->macros.len; i > 0; --i) {
            GroveAst *candidate = it->macros.items[i - 1];
            if (candidate && candidate->kind == AST_MACRO && grove_str_eq(candidate->name, name))
                return (GroveMacroHit){ .decl = candidate };
        }
    }
    return (GroveMacroHit){0};
}

static GroveMacroHit macro_find_definition_local(GroveAst *origin, GroveStr name) {
    GroveAst *block = origin ? origin->macro_scope : NULL;
    if (!block || block->kind != AST_BLOCK) return (GroveMacroHit){0};
    GroveMacroHit hit = {0};
    for (size_t i = 0; i < block->children.len; ++i) {
        GroveAst *candidate = block->children.items[i];
        if (candidate && candidate->kind == AST_MACRO && grove_str_eq(candidate->name, name)) hit.decl = candidate;
        if (candidate == origin) break;
    }
    return hit;
}

static GroveMacroHit macro_find(GroveCompiler *c, GroveAst *caller, GroveMacroScope *scope, GroveAst *call) {
    GroveMacroHit hit = {0};
    GroveStr name = macro_call_name(call);
    if (!name.data) return hit;

    if (call->a->kind == AST_STATIC_ACCESS) {
        GroveMacroHit associated = macro_find_associated(c, caller, call);
        if (associated.decl) return associated;
    }

    GroveStr wanted_path = {0};
    bool namespaced = false;
    /* `:` is the only syntax that can name an imported module.  Keeping
       `.` out of this branch is important: macro expansion happens before
       sema, so treating a field access as a namespace here would otherwise
       make `io.println()` work even though the surface language reserves
       module paths for `io:println()`.  A field access is left untouched and
       sema emits E310 when its base is an imported module alias. */
    if (call->a->kind == AST_STATIC_ACCESS &&
        call->a->a && call->a->a->kind == AST_NAME) {
        wanted_path = call->a->extra.data ? call->a->extra : macro_resolve_namespace_alias(c, caller, call->a->a->name);
        namespaced = wanted_path.data != NULL;
    }

    /* Member calls such as `text.str()` are runtime dispatch, not macro
       calls. A static path with no module alias is either a type-associated
       lookup (handled above) or an ordinary unresolved static expression;
       neither may fall through and accidentally invoke an unrelated free
       macro with the same final spelling. */
    if ((call->a->kind == AST_STATIC_ACCESS || call->a->kind == AST_FIELD_ACCESS) && !namespaced)
        return hit;

    if (!namespaced && call->a->kind == AST_NAME) {
        hit = call->macro_origin ? macro_find_definition_local(call->macro_origin, name)
                                 : macro_find_lexical(scope, name);
        if (hit.decl) {
            hit.module = caller;
            return hit;
        }
    }

    for (size_t mi = 0; mi < c->modules.len; ++mi) {
        GroveAst *module = c->modules.items[mi];
        bool eligible = module == caller;
        if (namespaced) eligible = macro_module_matches_import(module, wanted_path);
        if (!namespaced && module != caller) {
            /* Normal imports and the implicit core prelude use the identical
               import rule.  This makes print/println available because
               prelude.gv says `use core:io.*`, rather than because either
               macro name is compiler-recognized. */
            GroveAst *import_scopes[2] = { caller, c ? c->core_prelude : NULL };
            for (size_t si = 0; si < 2 && !eligible; ++si) {
                GroveAst *scope_module = import_scopes[si];
                for (size_t ui = 0; scope_module && ui < scope_module->children.len; ++ui) {
                    GroveAst *use = scope_module->children.items[ui];
                    if (macro_use_imports_symbol(use, name) &&
                        macro_module_matches_import(module, use->extra.data ? use->extra : use->name)) {
                        eligible = true;
                        break;
                    }
                }
            }
        }
        if (!eligible) continue;
        for (size_t i = 0; i < module->children.len; ++i) {
            GroveAst *candidate = module->children.items[i];
            if (!candidate || candidate->kind != AST_MACRO || !grove_str_eq(candidate->name, name)) continue;
            if (module != caller && !candidate->is_pub) continue;
            if (macro_module_has_runtime_symbol(module, name)) {
                grove_diag(c, GROVE_DIAG_ERROR, "E260", candidate->span,
                           "a macro and a runtime function cannot share one full path", "macro '%.*s' conflicts with a runtime declaration", (int)name.len, name.data);
                return (GroveMacroHit){0};
            }
            if (hit.decl) {
                grove_diag(c, GROVE_DIAG_ERROR, "E260", candidate->span,
                           "make one macro visible for this call", "ambiguous macro '%.*s'", (int)name.len, name.data);
                return (GroveMacroHit){0};
            }
            hit.decl = candidate;
            hit.module = module;
        }
    }
    return hit;
}

static GroveMacroBinding *binding_find(GroveMacroBindings *bindings, GroveStr name) {
    for (size_t i = 0; bindings && i < bindings->entries.len; ++i) {
        GroveMacroBinding *b = bindings->entries.items[i];
        if (b && grove_str_eq(b->name, name)) return b;
    }
    return NULL;
}

static GroveMacroBinding *binding_get(GroveMacroBindings *bindings, GroveStr name, GroveStr fragment) {
    GroveMacroBinding *found = binding_find(bindings, name);
    if (found) return found;
    GroveMacroBinding *b = calloc(1, sizeof(*b));
    if (!b) abort();
    b->name = name;
    b->fragment = fragment;
    grove_vec_push(&bindings->entries, b);
    return b;
}

static bool macro_fragment_kind_supported(GroveStr kind) {
    return grove_str_eq_c(kind, "expr") || grove_str_eq_c(kind, "literal") ||
           grove_str_eq_c(kind, "ident") || grove_str_eq_c(kind, "type") ||
           grove_str_eq_c(kind, "path") || grove_str_eq_c(kind, "pat") ||
           grove_str_eq_c(kind, "block") || grove_str_eq_c(kind, "stmt") ||
           grove_str_eq_c(kind, "item");
}

static void macro_validate_pattern_fragments(GroveCompiler *c, GroveAst *node) {
    if (!node) return;
    if (node->kind == AST_MACRO_CAPTURE && !macro_fragment_kind_supported(node->extra)) {
        grove_diag(c, GROVE_DIAG_ERROR, "E263", node->span,
                   "use expr, literal, ident, type, path, pat, block, stmt, or item",
                   "unknown macro fragment kind '%.*s'", (int)node->extra.len, node->extra.data);
    }
    macro_validate_pattern_fragments(c, node->a);
    macro_validate_pattern_fragments(c, node->b);
    macro_validate_pattern_fragments(c, node->c);
    for (size_t i = 0; i < node->children.len; ++i)
        macro_validate_pattern_fragments(c, node->children.items[i]);
}

static bool macro_pattern_declares_capture(const GroveAst *node, GroveStr name) {
    if (!node) return false;
    if (node->kind == AST_MACRO_CAPTURE && grove_str_eq(node->name, name)) return true;
    if (macro_pattern_declares_capture(node->a, name) ||
        macro_pattern_declares_capture(node->b, name) ||
        macro_pattern_declares_capture(node->c, name)) return true;
    for (size_t i = 0; i < node->children.len; ++i)
        if (macro_pattern_declares_capture(node->children.items[i], name)) return true;
    return false;
}

/* The old lowerer only noticed a misspelled `$capture` when an invocation
   happened to reach that branch; `$missing...` could even disappear silently
   when the matching repetition was empty. Validate replacement references at
   declaration time, before macro declarations leave the AST. */
static void macro_validate_template_captures(GroveCompiler *c, const GroveAst *pattern,
                                             const GroveAst *node) {
    if (!node) return;
    /* A macro emitted by another macro owns a new rule namespace. Its captures
       must be checked when that declaration is expanded, not against the outer
       macro's pattern. */
    if (node->kind == AST_MACRO) return;
    if ((node->kind == AST_MACRO_CAPTURE || node->kind == AST_MACRO_SPREAD) &&
        !macro_pattern_declares_capture(pattern, node->name)) {
        grove_diag(c, GROVE_DIAG_ERROR, "E263", node->span,
                   "reference a capture declared by this macro rule",
                   "macro replacement references unknown capture '%.*s'",
                   (int)node->name.len, node->name.data);
    }
    macro_validate_template_captures(c, pattern, node->a);
    macro_validate_template_captures(c, pattern, node->b);
    macro_validate_template_captures(c, pattern, node->c);
    for (size_t i = 0; i < node->children.len; ++i)
        macro_validate_template_captures(c, pattern, node->children.items[i]);
}

static bool macro_fragment_matches(GroveStr kind, const GroveAst *arg) {
    if (!arg) return false;
    if (grove_str_eq_c(kind, "expr") || grove_str_eq_c(kind, "pat") || grove_str_eq_c(kind, "stmt") || grove_str_eq_c(kind, "item")) return true;
    if (grove_str_eq_c(kind, "literal")) return arg->kind == AST_INT || arg->kind == AST_FLOAT || arg->kind == AST_BOOL || arg->kind == AST_STRING;
    if (grove_str_eq_c(kind, "ident")) return arg->kind == AST_NAME;
    if (grove_str_eq_c(kind, "path")) return arg->kind == AST_NAME || arg->kind == AST_FIELD_ACCESS || arg->kind == AST_STATIC_ACCESS;
    if (grove_str_eq_c(kind, "type")) return arg->kind == AST_NAME || arg->kind == AST_FIELD_ACCESS || arg->kind == AST_STATIC_ACCESS;
    if (grove_str_eq_c(kind, "block")) return arg->kind == AST_BLOCK;
    return false;
}

static size_t macro_group_capture_count(const GroveAst *group) {
    size_t n = 0;
    for (size_t i = 0; group && i < group->children.len; ++i) {
        GroveAst *part = group->children.items[i];
        if (part && part->kind == AST_MACRO_CAPTURE) n++;
        else if (part && part->kind == AST_MACRO_REPEAT) n += macro_group_capture_count(part->a);
    }
    return n;
}

static bool macro_match_one_capture(GroveCompiler *c, const GroveAst *capture, GroveAst *arg, GroveMacroBindings *out) {
    if (!macro_fragment_matches(capture->extra, arg)) return false;
    GroveMacroBinding *b = binding_get(out, capture->name, capture->extra);
    if (!grove_str_eq(b->fragment, capture->extra)) {
        grove_diag(c, GROVE_DIAG_ERROR, "E263", capture->span,
                   "use one fragment kind for each repeated capture name", "macro capture '%.*s' uses incompatible fragment kinds", (int)capture->name.len, capture->name.data);
        return false;
    }
    grove_vec_push(&b->values, arg);
    return true;
}

static bool macro_match_rule(GroveCompiler *c, const GroveAst *rule, GroveAst *call, GroveMacroBindings *out) {
    size_t ai = 0;
    GroveAst *pattern = rule ? rule->a : NULL;
    for (size_t pi = 0; pattern && pi < pattern->children.len; ++pi) {
        GroveAst *part = pattern->children.items[pi];
        if (!part || part->kind == AST_MACRO_TOKEN) continue; /* comma and literal punctuation */
        if (part->kind == AST_MACRO_CAPTURE) {
            if (ai >= call->children.len || !macro_match_one_capture(c, part, call->children.items[ai++], out)) return false;
            continue;
        }
        if (part->kind == AST_MACRO_REPEAT) {
            size_t width = macro_group_capture_count(part->a);
            if (width == 0) return false;
            size_t count = 0;
            while (ai + width <= call->children.len) {
                size_t local = 0;
                bool ok = true;
                for (size_t gi = 0; gi < part->a->children.len; ++gi) {
                    GroveAst *entry = part->a->children.items[gi];
                    if (!entry || entry->kind == AST_MACRO_TOKEN) continue;
                    if (entry->kind != AST_MACRO_CAPTURE || !macro_match_one_capture(c, entry, call->children.items[ai + local], out)) { ok = false; break; }
                    local++;
                }
                if (!ok) return false;
                ai += width;
                count++;
            }
            if (grove_str_eq_c(part->name, "+") && count == 0) return false;
            if (grove_str_eq_c(part->name, "?") && count > 1) return false;
            continue;
        }
        return false;
    }
    return ai == call->children.len;
}

static GroveAst *macro_new_name(GroveCompiler *c, GroveSpan span, GroveStr name) {
    GroveAst *n = grove_ast(c, AST_NAME, span);
    n->name = name;
    return n;
}

static GroveAst *macro_new_expr_stmt(GroveCompiler *c, GroveAst *expr) {
    GroveAst *s = grove_ast(c, AST_EXPR_STMT, expr ? expr->span : (GroveSpan){0});
    s->a = expr;
    return s;
}

static bool macro_repeat_measure(GroveMacroCloneCtx *ctx, const GroveAst *node,
                                 size_t *count, bool *saw_capture) {
    if (!node) return true;
    if (node->kind == AST_MACRO_CAPTURE || node->kind == AST_MACRO_SPREAD) {
        GroveMacroBinding *b = binding_find(ctx->bindings, node->name);
        /* A `*` pattern may bind no values at all. The missing entry is the
           empty sequence, not an invalid template reference. */
        size_t values_len = b ? b->values.len : 0;
        *saw_capture = true;
        if (*count == GROVE_MACRO_NO_REPEAT) *count = values_len;
        else if (*count != values_len) {
            grove_diag(ctx->compiler, GROVE_DIAG_ERROR, "E263", node->span,
                       "repeat captures that match the same number of arguments",
                       "macro repetition captures have incompatible lengths");
            return false;
        }
        return true;
    }
    if (!macro_repeat_measure(ctx, node->a, count, saw_capture) ||
        !macro_repeat_measure(ctx, node->b, count, saw_capture)) return false;
    /* c may be a semantic owner edge after analysis; template syntax has no
       owner edges, so only recurse into it for the syntax forms that own it. */
    if (node->kind == AST_TERNARY) {
        if (!macro_repeat_measure(ctx, node->c, count, saw_capture)) return false;
    } else if (node->kind != AST_FUNCTION && node->kind != AST_CALL && node->kind != AST_BINARY &&
               !macro_repeat_measure(ctx, node->c, count, saw_capture)) return false;
    for (size_t i = 0; i < node->children.len; ++i)
        if (!macro_repeat_measure(ctx, node->children.items[i], count, saw_capture)) return false;
    return true;
}

static GroveAst *macro_clone_binding(GroveMacroCloneCtx *ctx, const GroveAst *node) {
    GroveMacroBinding *b = binding_find(ctx->bindings, node->name);
    if (!b) {
        grove_diag(ctx->compiler, GROVE_DIAG_ERROR, "E263", node->span,
                   "reference a capture declared by this macro rule",
                   "macro replacement references unknown capture '%.*s'",
                   (int)node->name.len, node->name.data);
        return NULL;
    }
    if (b->values.len == 0) {
        grove_diag(ctx->compiler, GROVE_DIAG_ERROR, "E263", node->span,
                   "use an empty capture only inside its `$( ... )*` repetition",
                   "macro capture '%.*s' matched no arguments", (int)node->name.len, node->name.data);
        return NULL;
    }
    size_t index = 0;
    if (ctx->repeat_index != GROVE_MACRO_NO_REPEAT) {
        if (b->values.len == 1) index = 0;
        else if (ctx->repeat_index < b->values.len) index = ctx->repeat_index;
        else return NULL;
    } else if (b->values.len != 1) {
        /* A repeated binding must be consumed by `$( ... )*` or `...`, never
           silently select an arbitrary argument. */
        grove_diag(ctx->compiler, GROVE_DIAG_ERROR, "E263", node->span,
                   "consume repeated captures inside `$( ... )*` or with `...`",
                   "macro capture '%.*s' matched multiple arguments", (int)node->name.len, node->name.data);
        return NULL;
    }
    return macro_clone_node(ctx, b->values.items[index], false);
}

static void macro_clone_repeat_into(GroveMacroCloneCtx *ctx, const GroveAst *repeat,
                                    GroveVec *out, bool definition_site) {
    size_t count = GROVE_MACRO_NO_REPEAT;
    bool saw_capture = false;
    if (!repeat || !repeat->a || !macro_repeat_measure(ctx, repeat->a, &count, &saw_capture) || !saw_capture) {
        grove_diag(ctx->compiler, GROVE_DIAG_ERROR, "E263", repeat ? repeat->span : (GroveSpan){0},
                   "put a capture inside the repetition group", "macro repetition has no captured input");
        return;
    }
    if (count == GROVE_MACRO_NO_REPEAT) count = 0;
    if (grove_str_eq_c(repeat->name, "+") && count == 0) {
        grove_diag(ctx->compiler, GROVE_DIAG_ERROR, "E261", repeat->span,
                   "pass at least one argument", "`+` macro repetition matched no arguments");
        return;
    }
    if (grove_str_eq_c(repeat->name, "?") && count > 1) count = 1;
    for (size_t index = 0; index < count; ++index) {
        GroveMacroCloneCtx indexed = *ctx;
        indexed.repeat_index = index;
        for (size_t ci = 0; ci < repeat->a->children.len; ++ci) {
            GroveAst *child = repeat->a->children.items[ci];
            if (!child) continue;
            if (child->kind == AST_MACRO_REPEAT) {
                macro_clone_repeat_into(&indexed, child, out, definition_site);
                continue;
            }
            if (child->kind == AST_MACRO_SPREAD) {
                GroveMacroBinding *b = binding_find(indexed.bindings, child->name);
                if (b && index < b->values.len)
                    grove_vec_push(out, macro_clone_node(&indexed, b->values.items[index], false));
                continue;
            }
            GroveAst *cloned = macro_clone_node(&indexed, child, definition_site);
            if (cloned) grove_vec_push(out, cloned);
        }
    }
}

static GroveAst *macro_clone_node(GroveMacroCloneCtx *ctx, const GroveAst *node, bool definition_site) {
    if (!node) return NULL;
    if (node->kind == AST_MACRO_CAPTURE || node->kind == AST_MACRO_SPREAD)
        return macro_clone_binding(ctx, node);
    if (node->kind == AST_MACRO_REPEAT) return NULL; /* expanded by parent child-list */

    GroveSpan span = definition_site ? ctx->invocation_span : node->span;
    GroveAst *copy = grove_ast(ctx->compiler, node->kind, span);
    copy->name = node->name;
    copy->extra = node->extra;
    copy->alias = node->alias;
    copy->type = macro_clone_type(ctx, node->type);
    copy->a = macro_clone_node(ctx, node->a, definition_site);
    copy->b = macro_clone_node(ctx, node->b, definition_site);
    copy->c = macro_clone_node(ctx, node->c, definition_site);
    copy->flag = node->flag;
    copy->is_mut_ref = node->is_mut_ref;
    copy->macro = node->macro;
    copy->is_pub = node->is_pub;
    copy->is_const = node->is_const;
    copy->is_export = node->is_export;
    copy->is_extern = node->is_extern;
    copy->is_variadic = node->is_variadic;
    copy->is_local = node->is_local;
    copy->is_capture = node->is_capture;
    copy->is_generated = node->is_generated;
    copy->is_associated_type = node->is_associated_type;
    copy->is_type_pack = node->is_type_pack;
    copy->is_const_generic = node->is_const_generic;
    copy->int_value = node->int_value;
    copy->float_value = node->float_value;
    copy->ephemeral_format_args = node->ephemeral_format_args;
    copy->trait_decl = node->trait_decl;
    copy->trait_method = node->trait_method;
    copy->receiver_decl = node->receiver_decl;
    copy->macro_scope = node->macro_scope;
    copy->macro_origin = definition_site ? ctx->definition_macro : node->macro_origin;
    for (size_t i = 0; i < node->children.len; ++i) {
        GroveAst *child = node->children.items[i];
        if (!child) continue;
        /* A `$body:block` written as the only statement in a template block
           is a splice, not a block-valued expression.  Without this path,
           `for _ in 0..n { $body }` retained an AST_EXPR_STMT whose value was
           AST_BLOCK and later reached sema/backend as an impossible runtime
           expression. */
        if (copy->kind == AST_BLOCK) {
            macro_clone_template_statement_into(ctx, child, &copy->children, definition_site);
            continue;
        }
        if (child->kind == AST_MACRO_REPEAT) {
            macro_clone_repeat_into(ctx, child, &copy->children, definition_site);
            continue;
        }
        if (child->kind == AST_MACRO_SPREAD) {
            /* A repeated pattern can legitimately bind zero values.  In that
               case no binding entry exists and `$values...` simply contributes
               no call arguments. Declaration validation separately rejects a
               misspelled capture name. */
            GroveMacroBinding *b = binding_find(ctx->bindings, child->name);
            if (!b) continue;
            if (ctx->repeat_index != GROVE_MACRO_NO_REPEAT) {
                if (ctx->repeat_index < b->values.len)
                    grove_vec_push(&copy->children, macro_clone_node(ctx, b->values.items[ctx->repeat_index], false));
            } else {
                for (size_t j = 0; j < b->values.len; ++j)
                    grove_vec_push(&copy->children, macro_clone_node(ctx, b->values.items[j], false));
            }
            continue;
        }
        GroveAst *cloned = macro_clone_node(ctx, child, definition_site);
        if (cloned) grove_vec_push(&copy->children, cloned);
    }

    /* Hygiene: paths already qualified by a definition-site import retain the
       defining module, and bare helper calls are converted to an explicit
       namespace call. Captures were cloned as invocation-site syntax above. */
    if (definition_site && (copy->kind == AST_FIELD_ACCESS || copy->kind == AST_STATIC_ACCESS) &&
        copy->a && copy->a->kind == AST_NAME) {
        GroveStr path = macro_resolve_namespace_alias(ctx->compiler, ctx->definition_module, copy->a->name);
        if (path.data) copy->extra = path;
    }
    if (definition_site && copy->kind == AST_CALL && copy->a && copy->a->kind == AST_NAME &&
        macro_module_has_definition_symbol(ctx->definition_module, copy->a->name)) {
        GroveAst *base = macro_new_name(ctx->compiler, copy->a->span, grove_str("__grove_macro_definition"));
        /* This is compiler-produced hygiene metadata, not source-level dot
           namespace syntax. `extra` records the definition module directly,
           so sema can resolve a helper without making its synthetic base a
           user-visible alias. Source `module.member` has no such metadata and
           is rejected as E310. */
        GroveAst *access = grove_ast(ctx->compiler, AST_FIELD_ACCESS, copy->a->span);
        access->a = base;
        access->name = copy->a->name;
        access->extra.data = ctx->definition_module->name.data;
        access->extra.len = ctx->definition_module->name.len;
        copy->a = access;
    }
    return copy;
}

/* A direct capture in statement position has two valid forms:
   `$expr` becomes one expression statement, while `$body:block` splices the
   body statements into the surrounding generated block.  Treating both as a
   generic AST expression was the source of the post-parser failure for block
   captures. */
static void macro_clone_captured_statement_value_into(GroveMacroCloneCtx *ctx,
                                                       const GroveAst *template_stmt,
                                                       GroveAst *value,
                                                       GroveVec *out) {
    if (!value) return;
    if (value->kind == AST_BLOCK) {
        for (size_t i = 0; i < value->children.len; ++i) {
            GroveAst *statement = value->children.items[i];
            if (statement) grove_vec_push(out, statement);
        }
        return;
    }
    GroveAst *statement = grove_ast(ctx->compiler, AST_EXPR_STMT, value->span);
    statement->a = value;
    statement->flag = template_stmt ? template_stmt->flag : false;
    grove_vec_push(out, statement);
}

static void macro_clone_template_statement_into(GroveMacroCloneCtx *ctx, const GroveAst *item,
                                                GroveVec *out, bool definition_site) {
    if (!item || !out) return;
    if (item->kind == AST_MACRO_REPEAT) {
        macro_clone_repeat_into(ctx, item, out, definition_site);
        return;
    }
    if (item->kind == AST_EXPR_STMT && item->a &&
        (item->a->kind == AST_MACRO_CAPTURE || item->a->kind == AST_MACRO_SPREAD)) {
        const GroveAst *capture = item->a;
        GroveMacroBinding *binding = binding_find(ctx->bindings, capture->name);
        if (!binding) {
            /* An empty repeated capture is valid for `$values...` in
               statement position too. Misspelled names are diagnosed while
               validating the declaration, before any invocation is expanded. */
            if (capture->kind == AST_MACRO_SPREAD) return;
            grove_diag(ctx->compiler, GROVE_DIAG_ERROR, "E263", capture->span,
                       "reference a capture declared by this macro rule",
                       "macro replacement references unknown capture '%.*s'",
                       (int)capture->name.len, capture->name.data);
            return;
        }
        if (capture->kind == AST_MACRO_CAPTURE) {
            GroveAst *value = macro_clone_binding(ctx, capture);
            macro_clone_captured_statement_value_into(ctx, item, value, out);
            return;
        }
        /* `$values...` in statement position expands every captured argument
           as a statement and also flattens every captured block. */
        if (ctx->repeat_index != GROVE_MACRO_NO_REPEAT) {
            if (ctx->repeat_index < binding->values.len) {
                GroveAst *value = macro_clone_node(ctx, binding->values.items[ctx->repeat_index], false);
                macro_clone_captured_statement_value_into(ctx, item, value, out);
            }
        } else {
            for (size_t i = 0; i < binding->values.len; ++i) {
                GroveAst *value = macro_clone_node(ctx, binding->values.items[i], false);
                macro_clone_captured_statement_value_into(ctx, item, value, out);
            }
        }
        return;
    }
    GroveAst *cloned = macro_clone_node(ctx, item, definition_site);
    if (cloned) grove_vec_push(out, cloned);
}

static GroveAst *macro_clone_plain(GroveMacroCloneCtx *ctx, const GroveAst *node) {
    return macro_clone_node(ctx, node, true);
}

static bool macro_module_is_core_fmt(const GroveAst *module) {
    if (!module || !module->name.data) return false;
    const char *suffix = "/core/fmt.gv";
    size_t len = strlen(module->name.data), suffix_len = strlen(suffix);
    return (len >= suffix_len && memcmp(module->name.data + len - suffix_len, suffix, suffix_len) == 0) ||
           grove_str_eq_c(module->name, "core/fmt.gv");
}

/* `format_args` is intentionally the one compiler-recognized macro.  The
   check is about the stdlib declaration contract, never output or a value
   type: ordinary formatter methods are still selected by semantic analysis. */
static bool macro_is_format_intrinsic(GroveAst *macro, GroveAst *module) {
    return macro && macro->flag && grove_str_eq_c(macro->extra, "format_args") &&
           module && module->flag && macro_module_is_core_fmt(module) &&
           grove_str_eq_c(macro->name, "format_args");
}


static bool macro_diagnose_nonliteral_format_call(GroveCompiler *c, const GroveMacroHit *hit, GroveAst *call) {
    if (!c || !hit || !hit->decl || !call || call->children.len <= 1) return false;
    GroveAst *first_arg = call->children.items[0];
    if (!first_arg) return false;
    for (size_t ri = 0; ri < hit->decl->children.len; ++ri) {
        GroveAst *rule = hit->decl->children.items[ri];
        GroveAst *pattern = rule && rule->kind == AST_MACRO_RULE ? rule->a : NULL;
        GroveAst *first = pattern && pattern->children.len ? pattern->children.items[0] : NULL;
        if (first && first->kind == AST_MACRO_CAPTURE && grove_str_eq_c(first->extra, "literal") &&
            !macro_fragment_matches(first->extra, first_arg)) {
            grove_diag(c, GROVE_DIAG_ERROR, "E265", first_arg->span,
                       "use a string literal as the format text", "format string must be a string literal");
            return true;
        }
    }
    return false;
}

static GroveAst *macro_expand_expression_depth(GroveCompiler *c, GroveAst *module,
                                                   GroveMacroScope *scope, GroveAst *expr,
                                                   unsigned depth, GroveVec *prelude);

/* Blocks own lexical macro scopes. Any expression that crosses into a block
   must hand control back to the fixed-point block expander instead of walking
   it as a normal expression subtree. */
static GroveAst *macro_expand_expression_or_statement_container(GroveCompiler *c, GroveAst *module,
                                                                  GroveMacroScope *scope, GroveAst *node,
                                                                  unsigned depth, GroveVec *prelude) {
    if (!node) return NULL;
    if (node->kind == AST_BLOCK) {
        grove_lower_expand_block_scoped(c, module, node, scope);
        return node;
    }
    if (node->kind == AST_MATCH_ARM) {
        grove_lower_expand_nested_scoped(c, module, scope, node);
        return node;
    }
    return macro_expand_expression_depth(c, module, scope, node, depth, prelude);
}

static void macro_expand_children(GroveCompiler *c, GroveAst *module, GroveMacroScope *scope,
                                  GroveAst *node, unsigned depth, GroveVec *prelude) {
    if (!node) return;
    if (node->kind == AST_BLOCK) {
        grove_lower_expand_block_scoped(c, module, node, scope);
        return;
    }
    if (node->kind == AST_MATCH_ARM) {
        grove_lower_expand_nested_scoped(c, module, scope, node);
        return;
    }
    if (node->kind == AST_WHEN) {
        for (size_t i = 0; i < node->children.len; ++i) {
            GroveAst *arm = node->children.items[i];
            if (arm && arm->kind == AST_MATCH_ARM) arm->flag = node->flag;
        }
    }
    node->a = macro_expand_expression_or_statement_container(c, module, scope, node->a, depth, prelude);
    node->b = macro_expand_expression_or_statement_container(c, module, scope, node->b, depth, prelude);
    if (node->kind == AST_TERNARY)
        node->c = macro_expand_expression_or_statement_container(c, module, scope, node->c, depth, prelude);
    else if (node->kind != AST_FUNCTION && node->kind != AST_CALL && node->kind != AST_BINARY)
        node->c = macro_expand_expression_or_statement_container(c, module, scope, node->c, depth, prelude);
    for (size_t i = 0; i < node->children.len; ++i) {
        GroveAst *child = node->children.items[i];
        if (child && child->kind == AST_EXPR_STMT)
            child->a = macro_expand_expression_or_statement_container(c, module, scope, child->a, depth, prelude);
        else if (child && child->kind != AST_PARAM && child->kind != AST_ATTR && child->kind != AST_MACRO)
            macro_expand_children(c, module, scope, child, depth, prelude);
    }
}

static GroveMacroCloneCtx macro_clone_context(GroveCompiler *c, const GroveMacroHit *hit,
                                               GroveMacroBindings *bindings, GroveSpan span) {
    return (GroveMacroCloneCtx){
        .compiler = c,
        .definition_module = hit->module,
        .definition_macro = hit->decl,
        .member_owner = hit->owner,
        .member_actual = hit->owner_actual,
        .bindings = bindings,
        .expansion_id = grove_macro_expansion_serial++,
        .repeat_index = GROVE_MACRO_NO_REPEAT,
        .invocation_span = span,
    };
}

static GroveAst *macro_expand_expression_depth(GroveCompiler *c, GroveAst *module,
                                                   GroveMacroScope *scope, GroveAst *expr,
                                                   unsigned depth, GroveVec *prelude) {
    if (!expr) return NULL;
    if (depth > GROVE_MACRO_EXPANSION_LIMIT) {
        grove_diag(c, GROVE_DIAG_ERROR, "E266", expr->span,
                   "break the recursive macro expansion", "macro expansion recursion limit reached");
        return expr;
    }
    if (expr->kind != AST_CALL) {
        macro_expand_children(c, module, scope, expr, depth, prelude);
        return expr;
    }
    for (size_t i = 0; i < expr->children.len; ++i)
        expr->children.items[i] = macro_expand_expression_depth(c, module, scope,
                                                                  expr->children.items[i], depth, prelude);
    GroveMacroHit hit = macro_find(c, module, scope, expr);
    if (!hit.decl) {
        macro_expand_children(c, module, scope, expr->a, depth, prelude);
        return expr;
    }
    if (hit.decl->flag) {
        if (!macro_is_format_intrinsic(hit.decl, hit.module)) {
            grove_diag(c, GROVE_DIAG_ERROR, "E264", hit.decl->span,
                       "only core fmt may declare a macro intrinsic",
                       "unrecognized or unauthorized macro intrinsic '%.*s'",
                       (int)hit.decl->extra.len, hit.decl->extra.data);
            return expr;
        }
        GroveAst *expanded = grove_lower_expand_format_args_intrinsic(c, expr, prelude);
        if (expanded == expr) return expr;
        return macro_expand_expression_depth(c, module, scope, expanded, depth + 1, prelude);
    }
    for (size_t ri = 0; ri < hit.decl->children.len; ++ri) {
        GroveAst *rule = hit.decl->children.items[ri];
        if (!rule || rule->kind != AST_MACRO_RULE) continue;
        GroveMacroBindings bindings = {0};
        if (!macro_match_rule(c, rule, expr, &bindings)) continue;
        if (!rule->b || rule->b->children.len != 1 ||
            ((GroveAst *)rule->b->children.items[0])->kind != AST_EXPR_STMT) {
            grove_diag(c, GROVE_DIAG_ERROR, "E261", expr->span,
                       "use this macro in statement position or make its replacement a single expression",
                       "macro '%.*s' does not expand to one expression",
                       (int)hit.decl->name.len, hit.decl->name.data);
            return expr;
        }
        GroveMacroCloneCtx ctx = macro_clone_context(c, &hit, &bindings, expr->span);
        GroveAst *replacement = macro_clone_plain(&ctx, ((GroveAst *)rule->b->children.items[0])->a);
        if (!replacement) return expr;
        return macro_expand_expression_depth(c, module, scope, replacement, depth + 1, prelude);
    }
    if (macro_diagnose_nonliteral_format_call(c, &hit, expr)) return expr;
    grove_diag(c, GROVE_DIAG_ERROR, "E261", expr->span,
               "match one of the declared macro rules", "no rule of macro '%.*s' matches this invocation",
               (int)hit.decl->name.len, hit.decl->name.data);
    return expr;
}

bool grove_lower_expand_statement_macro_scoped(GroveCompiler *c, GroveAst *module,
                                                GroveMacroScope *scope, GroveAst *statement,
                                                GroveVec *out) {
    if (!statement || statement->kind != AST_EXPR_STMT || !statement->a ||
        statement->a->kind != AST_CALL) return false;
    GroveMacroHit hit = macro_find(c, module, scope, statement->a);
    if (!hit.decl) return false;
    if (hit.decl->flag) {
        GroveVec prelude = {0};
        GroveAst *value = macro_expand_expression_depth(c, module, scope, statement->a, 0, &prelude);
        for (size_t i = 0; i < prelude.len; ++i) grove_vec_push(out, prelude.items[i]);
        grove_vec_push(out, macro_new_expr_stmt(c, value));
        return true;
    }
    for (size_t ri = 0; ri < hit.decl->children.len; ++ri) {
        GroveAst *rule = hit.decl->children.items[ri];
        GroveMacroBindings bindings = {0};
        if (!rule || rule->kind != AST_MACRO_RULE ||
            !macro_match_rule(c, rule, statement->a, &bindings)) continue;
        GroveMacroCloneCtx ctx = macro_clone_context(c, &hit, &bindings, statement->span);
        for (size_t i = 0; rule->b && i < rule->b->children.len; ++i)
            macro_clone_template_statement_into(&ctx, rule->b->children.items[i], out, true);
        return true;
    }
    if (!macro_diagnose_nonliteral_format_call(c, &hit, statement->a)) {
        grove_diag(c, GROVE_DIAG_ERROR, "E261", statement->span,
                   "match one of the macro rules", "no rule of macro '%.*s' matches this invocation",
                   (int)hit.decl->name.len, hit.decl->name.data);
    }
    return true;
}

GroveAst *grove_lower_expand_expression_with_prelude_scoped(GroveCompiler *c, GroveAst *module,
                                                             GroveMacroScope *scope, GroveAst *expression,
                                                             GroveVec *prelude) {
    return macro_expand_expression_depth(c, module, scope, expression, 0, prelude);
}

GroveAst *grove_lower_expand_expression_scoped(GroveCompiler *c, GroveAst *module,
                                                GroveMacroScope *scope, GroveAst *expression) {
    return grove_lower_expand_expression_with_prelude_scoped(c, module, scope, expression, NULL);
}

GroveAst *grove_lower_expand_macro_call_to_block_scoped(GroveCompiler *c, GroveAst *module,
                                                         GroveMacroScope *scope, GroveAst *expression) {
    GroveVec prelude = {0};
    GroveAst *expanded = macro_expand_expression_depth(c, module, scope, expression, 0, &prelude);
    if (expanded == expression) return NULL;
    GroveAst *block = grove_ast(c, AST_BLOCK, expression->span);
    for (size_t i = 0; i < prelude.len; ++i) grove_vec_push(&block->children, prelude.items[i]);
    grove_vec_push(&block->children, macro_new_expr_stmt(c, expanded));
    return block;
}


static void macro_validate_one_declaration(GroveCompiler *c, GroveAst *module, GroveAst *m) {
    if (!m || m->kind != AST_MACRO) return;
    GroveAst *owner = m->receiver_decl ? m->receiver_decl : (m->c && m->c->kind == AST_STRUCT ? m->c : NULL);
    if (owner) {
        if (macro_member_has_runtime_symbol(owner, m->name)) {
            grove_diag(c, GROVE_DIAG_ERROR, "E260", m->span,
                       "use a distinct path for the macro and the runtime method",
                       "associated macro '%.*s:%.*s' conflicts with a method",
                       (int)owner->name.len, owner->name.data, (int)m->name.len, m->name.data);
        }
        if (m->flag) {
            grove_diag(c, GROVE_DIAG_ERROR, "E264", m->span,
                       "compiler macro intrinsics are module declarations",
                       "associated macro '%.*s:%.*s' cannot be an intrinsic",
                       (int)owner->name.len, owner->name.data, (int)m->name.len, m->name.data);
        }
    } else if (!m->is_local) {
        if (macro_module_has_runtime_symbol(module, m->name)) {
            grove_diag(c, GROVE_DIAG_ERROR, "E260", m->span,
                       "a macro and a runtime function cannot share one full path",
                       "macro '%.*s' conflicts with a runtime declaration", (int)m->name.len, m->name.data);
        }
        if (m->flag && !macro_is_format_intrinsic(m, module)) {
            grove_diag(c, GROVE_DIAG_ERROR, "E264", m->span,
                       "only core.fmt may declare @macro_intrinsic(\"format_args\")",
                       "unrecognized or unauthorized macro intrinsic '%.*s'", (int)m->extra.len, m->extra.data);
        }
    } else if (m->flag) {
        grove_diag(c, GROVE_DIAG_ERROR, "E264", m->span,
                   "compiler macro intrinsics are module declarations",
                   "local macro '%.*s' cannot be an intrinsic", (int)m->name.len, m->name.data);
    }
    for (size_t ri = 0; ri < m->children.len; ++ri) {
        GroveAst *rule = m->children.items[ri];
        if (!rule || rule->kind != AST_MACRO_RULE) continue;
        macro_validate_pattern_fragments(c, rule->a);
        macro_validate_template_captures(c, rule->a, rule->b);
    }
    if (!m->flag && m->children.len == 0) {
        grove_diag(c, GROVE_DIAG_ERROR, "E263", m->span,
                   "declare at least one rule for a normal macro", "macro '%.*s' has no rules",
                   (int)m->name.len, m->name.data);
    }
}

static void macro_validate_declaration_tree(GroveCompiler *c, GroveAst *module, GroveAst *node) {
    if (!node) return;
    if (node->kind == AST_MACRO) {
        macro_validate_one_declaration(c, module, node);
        return; /* template contents are not nested runtime declarations */
    }
    /* c holds several non-owning semantic/declaration links. Never walk it
       while validating source declarations. */
    macro_validate_declaration_tree(c, module, node->a);
    macro_validate_declaration_tree(c, module, node->b);
    for (size_t i = 0; i < node->children.len; ++i)
        macro_validate_declaration_tree(c, module, node->children.items[i]);
}

void grove_lower_validate_macro_declarations(GroveCompiler *c, GroveAst *module) {
    macro_validate_declaration_tree(c, module, module);
}

bool grove_lower_is_macro_decl(const GroveAst *node) {
    return node && node->kind == AST_MACRO;
}

bool grove_lower_contains_macro_placeholder(const GroveAst *node) {
    if (!node) return false;
    if (node->kind == AST_MACRO_CAPTURE || node->kind == AST_MACRO_SPREAD || node->kind == AST_MACRO_REPEAT || node->kind == AST_MACRO_RULE) return true;
    if (grove_lower_contains_macro_placeholder(node->a) || grove_lower_contains_macro_placeholder(node->b) || grove_lower_contains_macro_placeholder(node->c)) return true;
    for (size_t i = 0; i < node->children.len; ++i) if (grove_lower_contains_macro_placeholder(node->children.items[i])) return true;
    return false;
}

void grove_lower_diagnose_macro_placeholders(GroveCompiler *c, GroveAst *node) {
    if (!node) return;
    if (node->kind == AST_MACRO_CAPTURE || node->kind == AST_MACRO_SPREAD || node->kind == AST_MACRO_REPEAT || node->kind == AST_MACRO_RULE) {
        grove_diag(c, GROVE_DIAG_ERROR, "E262", node->span, "expand the macro before semantic analysis", "macro template syntax escaped into runtime code");
        return;
    }
    grove_lower_diagnose_macro_placeholders(c, node->a);
    grove_lower_diagnose_macro_placeholders(c, node->b);
    grove_lower_diagnose_macro_placeholders(c, node->c);
    for (size_t i = 0; i < node->children.len; ++i) grove_lower_diagnose_macro_placeholders(c, node->children.items[i]);
}
