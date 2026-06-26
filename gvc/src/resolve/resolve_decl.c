#include "../sema/sema_internal.h"

GroveAst *grove_sema_decl_module(GroveCompiler *c, GroveAst *decl) {
    if (!decl) return NULL;
    /* Top-level macro templates leave the runtime AST after lowering, but
       their declaration-site module remains the visibility boundary for
       selected imports and wildcard imports. */
    if (decl->kind == AST_MACRO && decl->macro_scope && decl->macro_scope->kind == AST_MODULE)
        return decl->macro_scope;
    for (size_t mi = 0; mi < c->modules.len; ++mi) {
        GroveAst *m = c->modules.items[mi];
        for (size_t i = 0; i < m->children.len; ++i) {
            if (m->children.items[i] == decl) return m;
        }
    }
    return NULL;
}

static bool grove_module_is_within_root(const GroveAst *module, const char *root) {
    if (!module || !module->name.data || !root || !*root) return false;
    char *canon_root = realpath(root, NULL);
    if (!canon_root) return false;
    size_t root_len = strlen(canon_root);
    bool inside = strncmp(module->name.data, canon_root, root_len) == 0 &&
                  (module->name.data[root_len] == '\0' || module->name.data[root_len] == '/');
    free(canon_root);
    return inside;
}

/* A library may split its implementation across private modules without
   accidentally publishing its ABI.  Visibility remains module-private to
   applications, but declarations inside the configured core or std roots are
   visible to sibling modules under that same library root.  This is a package
   boundary, not a name/path special case: any private std implementation can
   depend on another private std implementation, while project code cannot. */
static bool grove_same_library_package(Scope *scope, GroveAst *decl_module) {
    if (!scope || !scope->module || !decl_module) return false;
    GroveCompiler *c = scope->c;
    return (grove_module_is_within_root(scope->module, c->cfg.core_path) &&
            grove_module_is_within_root(decl_module, c->cfg.core_path));
}

bool grove_sema_decl_visible_from(Scope *scope, GroveAst *decl) {
    if (!decl) return false;
    GroveAst *visibility_decl = decl;
    /* Trait implementation methods are ordinary lowered functions, but their
       visibility belongs to the enclosing `impl Trait for Type` item.  The
       implementation is the public/private boundary; method-level `pub`
       would be redundant and would make a public implementation unusable
       from another module. */
    if (visibility_decl->kind == AST_FUNCTION && visibility_decl->c &&
        visibility_decl->c->kind == AST_TRAIT_IMPL)
        visibility_decl = visibility_decl->c;
    GroveAst *m = grove_sema_decl_module(scope->c, decl);
    if (!m || m == scope->module) return true;
    if (grove_same_library_package(scope, m)) return true;
    return visibility_decl->is_pub;
}

bool grove_sema_compiler_has_toplevel(Scope *scope, GroveStr name, GroveAstKind a, GroveAstKind b) {
    for (size_t mi = 0; mi < scope->c->modules.len; ++mi) {
        GroveAst *m = scope->c->modules.items[mi];
        for (size_t i = 0; i < m->children.len; ++i) {
            GroveAst *n = m->children.items[i];
            if (grove_sema_function_is_inherent_member(n)) continue;
            if ((n->kind == a || n->kind == b) && grove_str_eq(n->name, name) && grove_sema_decl_visible_from(scope, n)) return true;
        }
    }
    return false;
}

GroveAst *grove_sema_find_struct_decl_visible(Scope *scope, GroveStr name) {
    for (size_t mi = 0; mi < scope->c->modules.len; ++mi) {
        GroveAst *m = scope->c->modules.items[mi];
        for (size_t i = 0; i < m->children.len; ++i) {
            GroveAst *n = m->children.items[i];
            if ((n->kind == AST_STRUCT || n->kind == AST_DATA) && grove_str_eq(n->name, name) && grove_sema_decl_visible_from(scope, n)) return n;
        }
    }
    return NULL;
}

GroveAst *grove_sema_find_enum_decl_visible(Scope *scope, GroveStr name) {
    for (size_t mi = 0; mi < scope->c->modules.len; ++mi) {
        GroveAst *m = scope->c->modules.items[mi];
        for (size_t i = 0; i < m->children.len; ++i) {
            GroveAst *n = m->children.items[i];
            if (n->kind == AST_ENUM && grove_str_eq(n->name, name) && grove_sema_decl_visible_from(scope, n)) return n;
        }
    }
    return NULL;
}

GroveAst *grove_sema_find_struct_decl(GroveCompiler *c, GroveStr name) {
    for (size_t mi = 0; mi < c->modules.len; ++mi) {
        GroveAst *m = c->modules.items[mi];
        for (size_t i = 0; i < m->children.len; ++i) {
            GroveAst *n = m->children.items[i];
            if ((n->kind == AST_STRUCT || n->kind == AST_DATA) && grove_str_eq(n->name, name)) return n;
        }
    }
    return NULL;
}

GroveAst *grove_sema_find_enum_decl(GroveCompiler *c, GroveStr name) {
    for (size_t mi = 0; mi < c->modules.len; ++mi) {
        GroveAst *m = c->modules.items[mi];
        for (size_t i = 0; i < m->children.len; ++i) {
            GroveAst *n = m->children.items[i];
            if (n->kind == AST_ENUM && grove_str_eq(n->name, name)) return n;
        }
    }
    return NULL;
}

GroveAst *grove_sema_find_enum_variant_in(GroveAst *en, GroveStr variant) {
    for (size_t i = 0; en && i < en->children.len; ++i) {
        GroveAst *v = en->children.items[i];
        if (v->kind == AST_VARIANT && grove_str_eq(v->name, variant)) return v;
    }
    return NULL;
}

GroveAst *grove_sema_find_enum_variant(GroveCompiler *c, GroveStr enum_name, GroveStr variant) {
    GroveAst *en = grove_sema_find_enum_decl(c, enum_name);
    if (!en) return NULL;
    for (size_t i = 0; i < en->children.len; ++i) {
        GroveAst *v = en->children.items[i];
        if (v->kind == AST_VARIANT && grove_str_eq(v->name, variant)) return v;
    }
    return NULL;
}

GroveType *grove_sema_static_base_type(GroveCompiler *c, GroveAst *base) {
    if (!base) return NULL;
    if (base->type && (base->kind == AST_NAME || base->kind == AST_FIELD_ACCESS || base->kind == AST_STATIC_ACCESS))
        return base->type;
    if (base->kind == AST_NAME || base->kind == AST_FIELD_ACCESS || base->kind == AST_STATIC_ACCESS) {
        GroveType *t = grove_type(c, TYPE_NAMED, base->span);
        t->name = base->name;
        return t;
    }
    return NULL;
}

int grove_sema_struct_field_index(GroveCompiler *c, GroveType *base, GroveStr field, GroveType **out_type) {
    if (!base) return -1;
    if (base->kind == TYPE_SLICE) {
        if (grove_str_eq_c(field, "ptr")) {
            if (out_type) { GroveType *p = grove_sema_make_type(c, TYPE_POINTER, (GroveSpan){0}); p->elem = base->elem; *out_type = p; }
            return 0;
        }
        if (grove_str_eq_c(field, "len")) { if (out_type) *out_type = grove_sema_make_type(c, TYPE_USIZE, (GroveSpan){0}); return 1; }
        return -1;
    }
    if (base->kind != TYPE_NAMED && base->kind != TYPE_GENERIC) return -1;
    GroveAst *st = base->decl ? base->decl : grove_sema_find_struct_decl(c, base->name);
    if (!st) return -1;
    int idx = 0;
    for (size_t i = 0; i < st->children.len; ++i) {
        GroveAst *f = st->children.items[i];
        if (f->kind != AST_FIELD) continue;
        if (grove_str_eq(f->name, field)) { if (out_type) *out_type = grove_sema_substitute_type(c, f->type, st, base); return idx; }
        idx++;
    }
    return -1;
}

GroveAst *grove_sema_find_struct_field_node(GroveCompiler *c, GroveType *base, GroveStr field, GroveAst **out_struct) {
    if (!base || (base->kind != TYPE_NAMED && base->kind != TYPE_GENERIC)) return NULL;
    GroveAst *st = base->decl ? base->decl : grove_sema_find_struct_decl(c, base->name);
    if (out_struct) *out_struct = st;
    if (!st) return NULL;
    for (size_t i = 0; i < st->children.len; ++i) {
        GroveAst *f = st->children.items[i];
        if (f->kind == AST_FIELD && grove_str_eq(f->name, field)) return f;
    }
    return NULL;
}

/* Resolve a named path such as `mod1:Strooct` in a type position.
   The left side must be an imported module alias; the final component must
   be a public type exported by that module.  On success canonicalize the
   spelling to the declaration name and retain the declaration identity so
   later method dispatch, generic inference and LLVM naming see the same type
   as a directly imported `Strooct`. */
GroveAst *grove_sema_resolve_qualified_type(Scope *scope, GroveType *t) {
    if (!scope || !t || !t->name.data) return NULL;
    const char *colon = memrchr(t->name.data, ':', t->name.len);
    if (!colon) return NULL;
    size_t prefix_len = (size_t)(colon - t->name.data);
    GroveStr prefix = { t->name.data, prefix_len };
    GroveStr wanted = { colon + 1, t->name.len - prefix_len - 1 };

    /* Qualified language paths are currently rooted in an imported alias.
       Multi-segment paths are supported only when their root has an alias;
       their canonical module filename already lives in the alias metadata. */
    const char *first_colon = memchr(prefix.data, ':', prefix.len);
    GroveStr root = first_colon ? (GroveStr){ prefix.data, (size_t)(first_colon - prefix.data) } : prefix;
    Sym *ns = grove_sema_lookup_namespace(scope, root);
    if (!ns || !ns->node || !grove_sema_is_namespace_alias(ns->node)) return NULL;

    GroveStr key = ns->node->extra;
    for (size_t mi = 0; mi < scope->c->modules.len; ++mi) {
        GroveAst *m = scope->c->modules.items[mi];
        if (!grove_sema_module_matches_use_path(m, key)) continue;
        for (size_t i = 0; i < m->children.len; ++i) {
            GroveAst *decl = m->children.items[i];
            if (!decl || !grove_str_eq(decl->name, wanted)) continue;
            if (!(decl->kind == AST_STRUCT || decl->kind == AST_DATA || decl->kind == AST_ENUM || decl->kind == AST_TYPE_SIGNATURE)) continue;
            if (!grove_sema_decl_visible_from(scope, decl)) return NULL;
            t->decl = decl;
            t->name = decl->name;
            return decl;
        }
    }
    return NULL;
}

static bool grove_sema_is_self_associated_projection(GroveStr name) {
    static const char prefix[] = "Self:";
    return name.data && name.len > sizeof(prefix) - 1 &&
           memcmp(name.data, prefix, sizeof(prefix) - 1) == 0;
}

bool grove_sema_type_exists(Scope *scope, GroveType *t) {
    if (!t) return true;
    switch (t->kind) {
        case TYPE_INVALID: return false;
        case TYPE_UNIT: case TYPE_BOOL:
        case TYPE_I8: case TYPE_I16: case TYPE_I32: case TYPE_I64: case TYPE_I128:
        case TYPE_U8: case TYPE_U16: case TYPE_U32: case TYPE_U64: case TYPE_U128:
        case TYPE_F8: case TYPE_F16: case TYPE_F32: case TYPE_F64: case TYPE_F128:
        case TYPE_USIZE: return true;
        case TYPE_POINTER: case TYPE_SLICE:
            return grove_sema_type_exists(scope, t->elem);
        case TYPE_TUPLE:
            return grove_sema_validate_aggregate_type(scope, t);
        case TYPE_ARRAY:
            return grove_sema_validate_aggregate_type(scope, t);
        case TYPE_FUNCTION:
            for (size_t i = 0; i < t->args.len; ++i) if (!grove_sema_type_exists(scope, t->args.items[i])) return false;
            return grove_sema_type_exists(scope, t->elem);
        case TYPE_NAMED: case TYPE_GENERIC: {
            /* Associated projections are declared lexically by the enclosing
               trait (`Self:Output`). Trait validation resolves their concrete
               meaning against an implementation; ordinary type existence only
               needs to preserve the projection as a valid abstract type. */
            if (grove_str_eq_c(t->name, "Self") || grove_sema_is_self_associated_projection(t->name)) return true;
            GroveAst *qualified = grove_sema_resolve_qualified_type(scope, t);
            if (qualified) {
                size_t expect = grove_sema_generic_param_count(qualified);
                if (expect != t->args.len) {
                    grove_diag(scope->c, GROVE_DIAG_ERROR, "E250", (GroveSpan){0},
                              "write the full generic type, for example Result<I32, String>",
                              "%.*s expects %zu generic argument%s, got %zu",
                              (int)t->name.len, t->name.data, expect, expect == 1 ? "" : "s", t->args.len);
                    return false;
                }
                for (size_t i = 0; i < t->args.len; ++i) if (!grove_sema_type_exists(scope, t->args.items[i])) return false;
                return true;
            }
            Sym *sym = grove_sema_lookup_type(scope, t->name);
            if (sym && (grove_sema_is_generic_param_node(sym->node) || (sym->node && sym->node->is_type_pack))) return true;
            if (sym && sym->node && (sym->node->kind == AST_STRUCT || sym->node->kind == AST_DATA || sym->node->kind == AST_ENUM || sym->node->kind == AST_TYPE_SIGNATURE)) {
                t->decl = sym->node;
                for (size_t i = 0; i < t->args.len; ++i) if (!grove_sema_type_exists(scope, t->args.items[i])) return false;
                return true;
            }
            GroveAst *st = grove_sema_find_struct_decl_visible(scope, t->name);
            GroveAst *en = grove_sema_find_enum_decl_visible(scope, t->name);
            GroveAst *ts = grove_sema_find_type_signature_decl(scope, t->name);
            GroveAst *decl = st ? st : (en ? en : ts);
            if (!decl && !grove_sema_lookup_type(scope, t->name)) return false;
            if (decl) {
                size_t expect = grove_sema_generic_param_count(decl);
                if (expect != t->args.len) {
                    grove_diag(scope->c, GROVE_DIAG_ERROR, "E250", (GroveSpan){0},
                              "write the full generic type, for example Result<I32, String>",
                              "%.*s expects %zu generic argument%s, got %zu",
                              (int)t->name.len, t->name.data, expect, expect == 1 ? "" : "s", t->args.len);
                    return false;
                }
            }
            for (size_t i = 0; i < t->args.len; ++i) if (!grove_sema_type_exists(scope, t->args.items[i])) return false;
            return true;
        }
    }
    return false;
}
