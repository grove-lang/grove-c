#include "../sema/sema_internal.h"

GroveStr grove_sema_import_local_name(GroveStr path) {
    size_t start = 0;
    for (size_t i = 0; i < path.len; ++i) if (path.data[i] == ':') start = i + 1;
    return (GroveStr){ path.data + start, path.len - start };
}

bool grove_sema_is_namespace_alias(GroveAst *n) {
    return n && n->kind == AST_VAR && !n->a && !n->type;
}

/* A module import lives in the static namespace, not the value namespace.
   Keeping this check here means every semantic consumer shares the same
   shadowing rule: a real local value named `io` can use `io.field`, while an
   imported `io` alias must use the declared `io:member` namespace syntax. */
bool grove_sema_static_base_is_namespace_alias(Scope *scope, GroveAst *base) {
    if (!scope || !base || base->kind != AST_NAME) return false;
    if (grove_sema_lookup_value(scope, base->name)) return false;
    Sym *symbol = grove_sema_lookup_static_base(scope, base->name);
    return symbol && grove_sema_is_namespace_alias(symbol->node);
}

bool grove_sema_module_matches_use_path(GroveAst *m, GroveStr use_path) {
    if (!use_path.data || !m || !m->name.data) return true;
    size_t path_len = strlen(m->name.data);

    /* Resolved imports store their canonical file path in AST_USE.extra. */
    if (use_path.len >= 3 && memchr(use_path.data, '/', use_path.len)) {
        if (path_len == use_path.len && memcmp(m->name.data, use_path.data, use_path.len) == 0) return true;
        if (path_len >= use_path.len && memcmp(m->name.data + path_len - use_path.len, use_path.data, use_path.len) == 0) return true;
        return false;
    }

    size_t rel_len = use_path.len + 3;
    char *rel = malloc(rel_len + 1);
    if (!rel) return false;
    for (size_t i = 0; i < use_path.len; ++i) rel[i] = use_path.data[i] == ':' ? '/' : use_path.data[i];
    memcpy(rel + use_path.len, ".gv", 3);
    rel[rel_len] = '\0';
    bool ok = false;
    if (path_len >= rel_len && memcmp(m->name.data + path_len - rel_len, rel, rel_len) == 0) {
        ok = path_len == rel_len || m->name.data[path_len - rel_len - 1] == '/';
    }
    free(rel);
    return ok;
}

GroveStr grove_sema_use_module_key(GroveAst *u) {
    return (u && u->extra.data) ? u->extra : (u ? u->name : (GroveStr){0});
}

bool grove_sema_importable_decl_kind(GroveAst *n) {
    /* Neither inherent nor trait implementation methods are module exports.
       Both live in their receiver/trait member namespaces even though the
       AST keeps a flattened function registry for lowering and codegen. */
    return n && (n->kind == AST_STRUCT || n->kind == AST_DATA || n->kind == AST_ENUM ||
                 n->kind == AST_TYPE_SIGNATURE || n->kind == AST_TRAIT ||
                 (n->kind == AST_FUNCTION && !grove_sema_function_is_inherent_member(n) &&
                  !(n->c && n->c->kind == AST_TRAIT_IMPL)) || n->kind == AST_MACRO ||
                 n->kind == AST_VAR);
}

static bool grove_sema_macro_export_belongs_to_module(const GroveAst *macro,
                                                       const GroveAst *module) {
    return macro && macro->kind == AST_MACRO && module && macro->macro_scope == module;
}

static bool grove_sema_define_imported_symbol(Scope *top, GroveAst *module,
                                              GroveAst *decl, GroveStr wanted) {
    if (!grove_sema_importable_decl_kind(decl) || !grove_str_eq(decl->name, wanted) ||
        !grove_sema_decl_visible_from(top, decl))
        return false;
    grove_sema_define(top, decl, true);
    return true;
}

void grove_sema_define_one_symbol_from_module(Scope *top, GroveAst *m, GroveStr wanted,
                                               GroveAst *use_site, bool *found) {
    (void)use_site;
    bool imported = false;
    for (size_t i = 0; m && i < m->children.len; ++i) {
        imported |= grove_sema_define_imported_symbol(top, m, m->children.items[i], wanted);
    }
    /* Macro templates are intentionally removed from `module->children`
       before runtime semantic analysis. Their public export identity lives in
       `compiler->macro_exports`, so a selective import remains equivalent to
       wildcard macro visibility without keeping template AST in the backend. */
    for (size_t i = 0; top && top->c && i < top->c->macro_exports.len; ++i) {
        GroveAst *macro = top->c->macro_exports.items[i];
        if (grove_sema_macro_export_belongs_to_module(macro, m))
            imported |= grove_sema_define_imported_symbol(top, m, macro, wanted);
    }
    if (found) *found = *found || imported;
}

static void grove_sema_define_all_public_symbols_from_module(Scope *top, GroveAst *m) {
    for (size_t i = 0; m && i < m->children.len; ++i) {
        GroveAst *n = m->children.items[i];
        if (grove_sema_importable_decl_kind(n) && n->is_pub && grove_sema_decl_visible_from(top, n))
            grove_sema_define(top, n, true);
    }
    for (size_t i = 0; top && top->c && i < top->c->macro_exports.len; ++i) {
        GroveAst *macro = top->c->macro_exports.items[i];
        if (grove_sema_macro_export_belongs_to_module(macro, m) && macro->is_pub &&
            grove_sema_decl_visible_from(top, macro))
            grove_sema_define(top, macro, true);
    }
}

void grove_sema_define_use_import(Scope *top, GroveAst *u) {
    if (!top || !u || u->is_invalid) return;
    GroveCompiler *c = top->c;
    GroveStr local = grove_sema_import_local_name(u->name);
    GroveStr module_key = grove_sema_use_module_key(u);
    if (top->module && top->module->name.data && grove_sema_module_matches_use_path(top->module, module_key)) return;

    if (!u->flag && !u->macro) {
        GroveAst *ns = grove_ast(c, AST_VAR, u->span);
        ns->name = u->alias.data ? u->alias : local;
        /* Local-root namespaces cannot be reconstructed from a path suffix:
           both `super:` and `root:` therefore retain the canonical module key
           selected by import resolution. SDK namespaces keep their stable
           textual spelling for diagnostics and public API identity. */
        if ((u->name.len >= 6 && memcmp(u->name.data, "super:", 6) == 0) ||
            (u->name.len >= 5 && memcmp(u->name.data, "root:", 5) == 0))
            ns->extra = module_key;
        else ns->extra = u->name;
        grove_sema_define(top, ns, true);
        return;
    }

    if (u->macro) {
        for (size_t mi = 0; mi < c->modules.len; ++mi) {
            GroveAst *m = c->modules.items[mi];
            if (grove_sema_module_matches_use_path(m, module_key))
                grove_sema_define_all_public_symbols_from_module(top, m);
        }
        return;
    }

    /* Each selected name resolves independently. This is important for
       `use module.{Type, Trait, CONST, macro_name}`: no declaration family is
       privileged, and a missing symbol produces one actionable E305 rather
       than a cascade repeated for every later semantic pass. */
    for (size_t si = 0; si < u->children.len; ++si) {
        GroveAst *sn = u->children.items[si];
        if (!sn) continue;
        bool found = false;
        for (size_t mi = 0; mi < c->modules.len; ++mi) {
            GroveAst *m = c->modules.items[mi];
            if (!grove_sema_module_matches_use_path(m, module_key)) continue;
            grove_sema_define_one_symbol_from_module(top, m, sn->name, u, &found);
        }
        if (!found && !sn->is_invalid) {
            grove_diag(c, GROVE_DIAG_ERROR, "E305", sn->span,
                       "export the symbol with pub or import the module namespace",
                       "imported symbol '%.*s' was not found", (int)sn->name.len, sn->name.data);
            /* AST_NAME here is import-only metadata; marking it prevents the
               same failed request from being re-reported for every imported
               module during the binding-only semantic revisit. */
            sn->is_invalid = true;
        }
    }
}
