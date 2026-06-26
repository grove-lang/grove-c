#include "../sema/sema_internal.h"

GroveAst *grove_sema_resolve_namespace_const(Scope *scope, GroveAst *access) {
    if (!scope || !access || access->kind != AST_STATIC_ACCESS ||
        !access->a || access->a->kind != AST_NAME) return NULL;

    Sym *ns = grove_sema_lookup_static_base(scope, access->a->name);
    if (!ns || !grove_sema_is_namespace_alias(ns->node)) return NULL;

    GroveStr module_key = ns->node->extra;
    for (size_t mi = 0; mi < scope->c->modules.len; ++mi) {
        GroveAst *module = scope->c->modules.items[mi];
        if (!grove_sema_module_matches_use_path(module, module_key)) continue;
        for (size_t i = 0; i < module->children.len; ++i) {
            GroveAst *decl = module->children.items[i];
            if (!decl || decl->kind != AST_VAR || !decl->is_const) continue;
            if (!grove_str_eq(decl->name, access->name)) continue;
            if (!grove_sema_decl_visible_from(scope, decl)) continue;
            return decl;
        }
    }
    return NULL;
}
