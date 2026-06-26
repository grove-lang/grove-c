#include "../sema/sema_internal.h"

GroveType *grove_sema_substitute_type(GroveCompiler *c, GroveType *t, GroveAst *generic_decl, GroveType *actual) {
    if (!t) return NULL;
    if (actual && generic_decl && (t->kind == TYPE_NAMED || t->kind == TYPE_GENERIC)) {
        for (size_t i = 0; i < grove_sema_generic_param_count(generic_decl) && i < actual->args.len; ++i) {
            GroveAst *gp = grove_sema_generic_param_at(generic_decl, i);
            if (gp && grove_str_eq(gp->name, t->name)) return actual->args.items[i];
        }
    }
    GroveType *out = grove_type(c, t->kind, (GroveSpan){0});
    out->name = t->name;
    out->length = t->length;
    out->length_expr = t->length_expr;
    out->is_pack = t->is_pack;
    out->length_is_const_param = t->length_is_const_param;
    out->length_param = t->length_param;
    out->decl = t->decl;
    out->elem = grove_sema_substitute_type(c, t->elem, generic_decl, actual);
    for (size_t i = 0; i < t->args.len; ++i) grove_vec_push(&out->args, grove_sema_substitute_type(c, t->args.items[i], generic_decl, actual));
    return out;
}
