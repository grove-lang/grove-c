#include "sema_internal.h"

bool grove_sema_is_generic_param_node(GroveAst *p) {
    /* Const generics and packs are lexical pattern bindings, not regular
       monomorphized type arguments. */
    return p && p->kind == AST_PARAM && p->is_const && !p->is_const_generic && !p->is_type_pack &&
           !p->macro && !grove_str_eq_c(p->name, "self");
}

bool grove_sema_is_const_generic_param_node(GroveAst *p) {
    return p && p->kind == AST_PARAM && p->is_const && p->is_const_generic &&
           !p->macro && !p->is_capture;
}

bool grove_sema_is_scope_generic_param_node(GroveAst *p) {
    return grove_sema_is_generic_param_node(p) || grove_sema_is_const_generic_param_node(p) ||
           (p && p->kind == AST_PARAM && p->is_const && p->is_type_pack && !p->macro && !p->is_capture);
}

bool grove_sema_is_value_param_node(GroveAst *p) {
    return p && p->kind == AST_PARAM && !p->is_const && !p->macro && !p->is_capture &&
           (p->type || grove_str_eq_c(p->name, "self"));
}

size_t grove_sema_generic_param_count(GroveAst *decl) {
    size_t n = 0;
    for (size_t i = 0; decl && i < decl->children.len; ++i) if (grove_sema_is_generic_param_node(decl->children.items[i])) n++;
    return n;
}

GroveAst *grove_sema_generic_param_at(GroveAst *decl, size_t index) {
    size_t n = 0;
    for (size_t i = 0; decl && i < decl->children.len; ++i) {
        GroveAst *p = decl->children.items[i];
        if (!grove_sema_is_generic_param_node(p)) continue;
        if (n == index) return p;
        n++;
    }
    return NULL;
}

bool grove_sema_is_generic_param_name(GroveAst *decl, GroveStr name, size_t *out_index) {
    size_t n = 0;
    for (size_t i = 0; decl && i < decl->children.len; ++i) {
        GroveAst *p = decl->children.items[i];
        if (!grove_sema_is_generic_param_node(p)) continue;
        if (grove_str_eq(p->name, name)) {
            if (out_index) *out_index = n;
            return true;
        }
        n++;
    }
    return false;
}

void grove_sema_infer_ctx_init(InferCtx *ic, GroveCompiler *c, GroveAst *decl) {
    memset(ic, 0, sizeof(*ic));
    ic->c = c;
    ic->decl = decl;
    ic->len = grove_sema_generic_param_count(decl);
    if (ic->len > 32) ic->len = 32;
    for (size_t i = 0; i < ic->len; ++i) {
        GroveAst *gp = grove_sema_generic_param_at(decl, i);
        if (gp) ic->binds[i].name = gp->name;
    }
}

bool grove_sema_type_contains_unbound_generic(InferCtx *ic, GroveType *t) {
    if (!ic || !t) return false;
    if (t->kind == TYPE_NAMED || t->kind == TYPE_GENERIC) {
        size_t idx = 0;
        if (grove_sema_is_generic_param_name(ic->decl, t->name, &idx)) {
            return idx >= ic->len || !ic->binds[idx].bound;
        }
    }
    if (grove_sema_type_contains_unbound_generic(ic, t->elem)) return true;
    for (size_t i = 0; i < t->args.len; ++i) if (grove_sema_type_contains_unbound_generic(ic, t->args.items[i])) return true;
    return false;
}

bool grove_sema_bind_generic_type(InferCtx *ic, size_t idx, GroveType *actual) {
    if (!ic || idx >= ic->len || !actual) return false;
    if (ic->binds[idx].bound) {
        if (!grove_sema_type_same(ic->binds[idx].type, actual)) {
            /* Numeric widening may satisfy a concrete parameter, but a generic type
               parameter must infer one stable concrete type. */
            ic->failed = true;
            return false;
        }
        return true;
    }
    ic->binds[idx].type = actual;
    ic->binds[idx].bound = true;
    return true;
}

bool grove_sema_unify_generic_type(InferCtx *ic, GroveType *pattern, GroveType *actual) {
    if (!pattern || !actual || !ic) return false;
    if (pattern->kind == TYPE_NAMED || pattern->kind == TYPE_GENERIC) {
        size_t idx = 0;
        if (grove_sema_is_generic_param_name(ic->decl, pattern->name, &idx)) return grove_sema_bind_generic_type(ic, idx, actual);
    }
    if (pattern->kind == TYPE_FUNCTION) {
        if (actual->kind != TYPE_FUNCTION || pattern->args.len != actual->args.len) return false;
        for (size_t i = 0; i < pattern->args.len; ++i)
            if (!grove_sema_unify_generic_type(ic, pattern->args.items[i], actual->args.items[i])) return false;
        return grove_sema_unify_generic_type(ic, pattern->elem, actual->elem);
    }
    if (pattern->kind == TYPE_POINTER) {
        if (actual->kind != TYPE_POINTER) return false;
        return grove_sema_unify_generic_type(ic, pattern->elem, actual->elem);
    }
    if (pattern->kind == TYPE_SLICE) {
        /* Array-to-slice coercion participates in generic inference.  The
           fixed length never binds a type parameter; only the element type
           does, exactly as it would for an actual slice argument. */
        if (actual->kind != TYPE_SLICE && actual->kind != TYPE_ARRAY) return false;
        return grove_sema_unify_generic_type(ic, pattern->elem, actual->elem);
    }
    if (pattern->kind == TYPE_ARRAY) {
        return actual->kind == TYPE_ARRAY && pattern->length == actual->length &&
               grove_sema_unify_generic_type(ic, pattern->elem, actual->elem);
    }
    if (pattern->kind == TYPE_TUPLE) {
        if (actual->kind != TYPE_TUPLE || pattern->args.len != actual->args.len) return false;
        for (size_t i = 0; i < pattern->args.len; ++i)
            if (!grove_sema_unify_generic_type(ic, pattern->args.items[i], actual->args.items[i])) return false;
        return true;
    }
    if (pattern->kind == TYPE_NAMED || pattern->kind == TYPE_GENERIC) {
        if (!(actual->kind == TYPE_NAMED || actual->kind == TYPE_GENERIC)) return false;
        if (!grove_str_eq(pattern->name, actual->name)) return false;
        if (pattern->args.len != actual->args.len) return false;
        for (size_t i = 0; i < pattern->args.len; ++i)
            if (!grove_sema_unify_generic_type(ic, pattern->args.items[i], actual->args.items[i])) return false;
        return true;
    }
    return grove_sema_types_compatible(actual, NULL, pattern);
}

GroveType *grove_sema_clone_type_with_bindings(GroveCompiler *c, GroveType *t, InferCtx *ic) {
    if (!t) return NULL;
    if (ic && (t->kind == TYPE_NAMED || t->kind == TYPE_GENERIC)) {
        size_t idx = 0;
        if (grove_sema_is_generic_param_name(ic->decl, t->name, &idx)) {
            if (idx < ic->len && ic->binds[idx].bound) return ic->binds[idx].type;
            return t;
        }
    }
    GroveType *out = grove_type(c, t->kind, t->name.data ? (GroveSpan){0} : (GroveSpan){0});
    out->name = t->name;
    out->length = t->length;
    out->length_expr = t->length_expr;
    out->is_pack = t->is_pack;
    out->length_is_const_param = t->length_is_const_param;
    out->length_param = t->length_param;
    out->decl = t->decl;
    out->elem = grove_sema_clone_type_with_bindings(c, t->elem, ic);
    for (size_t i = 0; i < t->args.len; ++i)
        grove_vec_push(&out->args, grove_sema_clone_type_with_bindings(c, t->args.items[i], ic));
    return out;
}

GroveType *grove_sema_actual_type_from_bindings(GroveCompiler *c, GroveAst *decl, InferCtx *ic) {
    if (!decl || !ic) return NULL;
    GroveType *actual = grove_type(c, TYPE_GENERIC, decl->span);
    actual->name = decl->name;
    actual->decl = decl;
    for (size_t i = 0; i < grove_sema_generic_param_count(decl); ++i) {
        if (i >= ic->len || !ic->binds[i].bound) return NULL;
        grove_vec_push(&actual->args, ic->binds[i].type);
    }
    return actual;
}

bool grove_sema_seed_bindings_from_explicit_type(InferCtx *ic, GroveType *explicit_ty) {
    if (!ic || !explicit_ty) return true;
    if (grove_sema_generic_param_count(ic->decl) != explicit_ty->args.len) return false;
    for (size_t i = 0; i < explicit_ty->args.len && i < ic->len; ++i)
        if (!grove_sema_bind_generic_type(ic, i, explicit_ty->args.items[i])) return false;
    return !ic->failed;
}

int grove_sema_generic_arg_score(InferCtx *ic, GroveType *arg, GroveAst *arg_expr, GroveType *param) {
    if (!param) return 1000;
    if (!arg) return 1000;
    GroveType *concrete = grove_sema_clone_type_with_bindings(ic->c, param, ic);
    if (grove_sema_type_contains_unbound_generic(ic, concrete)) {
        if (!grove_sema_unify_generic_type(ic, param, arg)) return 1000;
        concrete = grove_sema_clone_type_with_bindings(ic->c, param, ic);
    }
    int s = grove_sema_arg_score(arg, arg_expr, concrete);
    if (s >= 1000 && grove_sema_unify_generic_type(ic, param, arg)) {
        concrete = grove_sema_clone_type_with_bindings(ic->c, param, ic);
        s = grove_sema_arg_score(arg, arg_expr, concrete);
    }
    return s;
}

GroveType *grove_sema_explicit_call_generic_args_on_call(GroveAst *call) {
    if (!call || !call->a) return NULL;
    GroveAst *callee = call->a;
    if (callee->kind == AST_NAME && callee->type && callee->type->kind == TYPE_GENERIC) return callee->type;
    if ((callee->kind == AST_STATIC_ACCESS || callee->kind == AST_FIELD_ACCESS) && callee->type && callee->type->kind == TYPE_GENERIC) return callee->type;
    return NULL;
}

GroveType *grove_sema_explicit_receiver_generic_args_on_call(GroveAst *call) {
    if (!call || !call->a) return NULL;
    GroveAst *callee = call->a;
    if ((callee->kind == AST_STATIC_ACCESS || callee->kind == AST_FIELD_ACCESS) && callee->a && callee->a->kind == AST_NAME && callee->a->type && callee->a->type->kind == TYPE_GENERIC) return callee->a->type;
    return NULL;
}

bool grove_sema_seed_unbound_bindings_from_explicit_type(InferCtx *ic, GroveType *explicit_ty) {
    if (!ic || !explicit_ty) return true;
    size_t next = 0;
    for (size_t ai = 0; ai < explicit_ty->args.len; ++ai) {
        while (next < ic->len && ic->binds[next].bound) next++;
        if (next >= ic->len) return false;
        if (!grove_sema_bind_generic_type(ic, next, explicit_ty->args.items[ai])) return false;
        next++;
    }
    return !ic->failed;
}

size_t grove_sema_function_value_param_count(GroveAst *fn) {
    size_t n = 0;
    for (size_t i = 0; fn && i < fn->children.len; ++i) if (grove_sema_is_value_param_node(fn->children.items[i])) n++;
    return n;
}

GroveAst *grove_sema_function_value_param_at(GroveAst *fn, size_t index) {
    size_t n = 0;
    for (size_t i = 0; fn && i < fn->children.len; ++i) {
        GroveAst *p = fn->children.items[i];
        if (!grove_sema_is_value_param_node(p)) continue;
        if (n == index) return p;
        n++;
    }
    return NULL;
}

void grove_sema_ensure_implicit_method_param_types(Scope *scope, GroveAst *fn) {
    if (!scope || !fn || fn->kind != AST_FUNCTION || !fn->extra.data) return;

    GroveAst *recv_decl = fn->receiver_decl ? fn->receiver_decl : grove_sema_find_struct_decl(scope->c, fn->extra);
    if (!recv_decl) recv_decl = grove_sema_find_enum_decl(scope->c, fn->extra);
    size_t recv_gcount = recv_decl ? grove_sema_generic_param_count(recv_decl) : 0;

    GroveAst *self_param = grove_sema_function_value_param_at(fn, 0);
    if (self_param && self_param->kind == AST_PARAM && grove_str_eq_c(self_param->name, "self") && !self_param->type) {
        GroveType *self_ty = NULL;
        if (fn->c && fn->c->kind == AST_TRAIT_IMPL)
            self_ty = grove_sema_trait_impl_receiver_type(scope, fn->c);
        if (!self_ty) {
            GroveTypeKind prim_kind = TYPE_INVALID;
            if (!recv_gcount && grove_sema_primitive_kind_from_name(fn->extra, &prim_kind)) {
                self_ty = grove_type(scope->c, prim_kind, self_param->span);
                self_ty->name = fn->extra;
            } else {
                self_ty = grove_type(scope->c, recv_gcount ? TYPE_GENERIC : TYPE_NAMED, self_param->span);
                self_ty->name = fn->extra;
                self_ty->decl = recv_decl;
            }
            for (size_t gi = 0; gi < recv_gcount; ++gi) {
                GroveAst *gp = grove_sema_generic_param_at(fn, gi);
                if (!gp) break;
                GroveType *gt = grove_type(scope->c, TYPE_NAMED, gp->span);
                gt->name = gp->name;
                grove_vec_push(&self_ty->args, gt);
            }
        }
        self_param->type = self_ty;
    }

    if (grove_sema_is_operator_method_name(fn->name)) {
        self_param = grove_sema_function_value_param_at(fn, 0);
        GroveType *rhs_ty = self_param ? self_param->type : NULL;
        for (size_t j = 0; j < fn->children.len; ++j) {
            GroveAst *ch = fn->children.items[j];
            if (ch && ch->kind == AST_PARAM && grove_str_eq_c(ch->name, "rhs") && !ch->type) ch->type = rhs_ty;
        }
    }
}
