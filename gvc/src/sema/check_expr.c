#include "sema_internal.h"

static bool grove_sema_fieldless_enum_equality(Scope *scope, GroveType *left, GroveType *right);

/* Postfix `?` is defined by two compiler protocol contracts.  The contract
   names the public surface it binds; the compiler never assumes the spelling
   of a carrier, an error variant, a trait method, or a flow enum member. */
static GroveAst *try_protocol_trait(Scope *scope, const char *protocol) {
    for (size_t mi = 0; scope && mi < scope->c->modules.len; ++mi) {
        GroveAst *module = scope->c->modules.items[mi];
        for (size_t i = 0; module && i < module->children.len; ++i) {
            GroveAst *node = module->children.items[i];
            if (!node || node->kind != AST_TRAIT || !grove_sema_decl_visible_from(scope, node)) continue;
            if (grove_sema_find_compiler_attr_value(node, "protocol", protocol)) return node;
        }
    }
    return NULL;
}

static GroveAst *try_named_trait(Scope *scope, GroveStr name) {
    for (size_t mi = 0; scope && name.data && mi < scope->c->modules.len; ++mi) {
        GroveAst *module = scope->c->modules.items[mi];
        for (size_t i = 0; module && i < module->children.len; ++i) {
            GroveAst *node = module->children.items[i];
            if (node && node->kind == AST_TRAIT && grove_str_eq(node->name, name) &&
                grove_sema_decl_visible_from(scope, node)) return node;
        }
    }
    return NULL;
}

static GroveAst *try_named_enum(Scope *scope, GroveStr name) {
    for (size_t mi = 0; scope && name.data && mi < scope->c->modules.len; ++mi) {
        GroveAst *module = scope->c->modules.items[mi];
        for (size_t i = 0; module && i < module->children.len; ++i) {
            GroveAst *node = module->children.items[i];
            if (node && node->kind == AST_ENUM && grove_str_eq(node->name, name) &&
                grove_sema_decl_visible_from(scope, node)) return node;
        }
    }
    return NULL;
}

static GroveAst *try_protocol_role(GroveAst *trait, const char *role) {
    GroveAst *protocol = grove_sema_find_compiler_attr(trait, "protocol");
    return grove_sema_find_attr_named_arg(protocol, role);
}

static GroveAst *try_impl_method(GroveAst *impl, GroveStr public_name) {
    for (size_t i = 0; impl && public_name.data && i < impl->children.len; ++i) {
        GroveAst *node = impl->children.items[i];
        if (node && node->kind == AST_FUNCTION && grove_str_eq(node->name, public_name)) return node;
    }
    return NULL;
}

static GroveAst *try_find_impl(Scope *scope, GroveAst *trait, GroveType *receiver) {
    for (size_t mi = 0; scope && trait && mi < scope->c->modules.len; ++mi) {
        GroveAst *module = scope->c->modules.items[mi];
        for (size_t i = 0; module && i < module->children.len; ++i) {
            GroveAst *impl = module->children.items[i];
            if (!impl || impl->kind != AST_TRAIT_IMPL || impl->is_invalid ||
                !grove_str_eq(impl->name, trait->name) ||
                !grove_sema_decl_visible_from(scope, impl)) continue;
            if (grove_sema_trait_impl_applies(scope, impl, receiver)) return impl;
        }
    }
    return NULL;
}

static GroveAst *try_flow_variant(GroveAst *flow, GroveStr public_name) {
    for (size_t i = 0; flow && public_name.data && i < flow->children.len; ++i) {
        GroveAst *variant = flow->children.items[i];
        if (variant && variant->kind == AST_VARIANT && grove_str_eq(variant->name, public_name)) return variant;
    }
    return NULL;
}

static GroveType *try_variant_payload_type(Scope *scope, GroveAst *flow, GroveType *actual,
                                           GroveAst *variant) {
    size_t count = 0;
    GroveAst *payload = NULL;
    for (size_t i = 0; variant && i < variant->children.len; ++i) {
        GroveAst *item = variant->children.items[i];
        if (item && item->kind == AST_PARAM && item->type) { count++; payload = item; }
    }
    if (count != 1 || !payload) return NULL;
    return grove_sema_substitute_type(scope->c, payload->type, flow, actual);
}

static bool try_impl_residual_matches(Scope *scope, GroveAst *impl,
                                      GroveType *return_type, GroveType *residual) {
    if (!impl || !impl->trait_type || impl->trait_type->args.len != 1) return false;
    InferCtx infer = {0};
    grove_sema_infer_ctx_init(&infer, scope->c, impl);
    if (!grove_sema_unify_generic_type(&infer, impl->type, return_type)) return false;
    GroveType *pattern = grove_sema_clone_type_with_bindings(scope->c,
        impl->trait_type->args.items[0], &infer);
    return pattern && grove_sema_type_same(pattern, residual);
}

static GroveAst *try_find_from_residual_impl(Scope *scope, GroveAst *trait,
                                              GroveType *return_type, GroveType *residual) {
    for (size_t mi = 0; scope && trait && mi < scope->c->modules.len; ++mi) {
        GroveAst *module = scope->c->modules.items[mi];
        for (size_t i = 0; module && i < module->children.len; ++i) {
            GroveAst *impl = module->children.items[i];
            if (!impl || impl->kind != AST_TRAIT_IMPL || impl->is_invalid ||
                !grove_str_eq(impl->name, trait->name) ||
                !grove_sema_decl_visible_from(scope, impl)) continue;
            if (grove_sema_trait_impl_applies(scope, impl, return_type) &&
                try_impl_residual_matches(scope, impl, return_type, residual)) return impl;
        }
    }
    return NULL;
}

static GroveType *try_resolve_method_return(Scope *scope, GroveAst *impl,
                                             GroveAst *method, GroveType *receiver) {
    if (!method || !method->type) return NULL;
    InferCtx infer = {0};
    grove_sema_infer_ctx_init(&infer, scope->c, impl);
    if (!grove_sema_unify_generic_type(&infer, impl->type, receiver)) return NULL;
    return grove_sema_clone_type_with_bindings(scope->c, method->type, &infer);
}

static void grove_sema_try_expr(Scope *scope, GroveAst *e) {
    if (!scope || !e || !e->a) return;
    grove_sema_sema_expr(scope, e->a);
    GroveType *receiver = grove_sema_infer_expr_type(scope, e->a);
    if (!receiver) return;

    GroveAst *try_trait = try_protocol_trait(scope, "try");
    GroveAst *branch_role = try_protocol_role(try_trait, "branch");
    GroveAst *flow_role = try_protocol_role(try_trait, "flow");
    GroveAst *break_role = try_protocol_role(try_trait, "failure");
    GroveAst *continue_role = try_protocol_role(try_trait, "success");
    GroveAst *residual_role = try_protocol_role(try_trait, "residual");
    GroveAst *from_role = try_protocol_role(try_trait, "from");
    GroveAst *from_trait = residual_role ? try_named_trait(scope, residual_role->extra) : NULL;
    GroveAst *flow = flow_role ? try_named_enum(scope, flow_role->extra) : NULL;
    if (!try_trait || !from_trait || !branch_role || !flow_role || !break_role ||
        !continue_role || !residual_role || !from_role || !flow) {
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E344", e->span,
                   "import a complete @[protocol(\"try\", ...)] contract",
                   "postfix '?' requires the `try` protocol and its declared residual adapter");
        return;
    }
    GroveAst *impl = try_find_impl(scope, try_trait, receiver);
    GroveAst *branch = try_impl_method(impl, branch_role->extra);
    if (!impl || !branch) {
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E344", e->span,
                   "implement the branch method selected by the Try protocol contract",
                   "type does not provide the Try protocol required by '?'");
        return;
    }
    GroveType *flow_type = try_resolve_method_return(scope, impl, branch, receiver);
    if (!flow_type || !(flow_type->kind == TYPE_NAMED || flow_type->kind == TYPE_GENERIC) ||
        !grove_str_eq(flow_type->name, flow->name)) {
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E344", e->span,
                   "the protocol branch method must return the flow enum selected by @[protocol(...)]",
                   "Try protocol branch return does not use its declared flow enum");
        return;
    }
    GroveAst *break_variant = try_flow_variant(flow, break_role->extra);
    GroveAst *continue_variant = try_flow_variant(flow, continue_role->extra);
    GroveType *residual = try_variant_payload_type(scope, flow, flow_type, break_variant);
    GroveType *output = try_variant_payload_type(scope, flow, flow_type, continue_variant);
    if (!break_variant || !continue_variant || !residual || !output) {
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E344", e->span,
                   "declare one single-payload break and continue variant in the Try protocol contract",
                   "Try protocol flow layout is invalid");
        return;
    }
    if (!scope->return_type || grove_sema_type_is_unit(scope->return_type)) {
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E345", e->span,
                   "use '?' inside a function that returns a protocol-compatible value",
                   "postfix '?' cannot early-return from a unit function");
        return;
    }
    GroveAst *from_impl = try_find_from_residual_impl(scope, from_trait,
                                                       scope->return_type, residual);
    GroveAst *from_method = try_impl_method(from_impl, from_role->extra);
    if (!from_impl || !from_method) {
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E345", e->span,
                   "implement the residual adapter method named by @[protocol(\"try\", ...)]",
                   "function return type cannot absorb the residual produced by '?'");
        return;
    }
    e->type = output;
    e->value_type = flow_type;
    e->try_impl = impl;
    e->try_from_residual_impl = from_impl;
    e->try_control_flow = flow;
    e->try_break_variant = break_variant;
    e->try_continue_variant = continue_variant;
    e->try_residual_type = residual;
    e->b = branch;
    e->c = from_method;
}

bool grove_sema_reject_dot_namespace_access(Scope *scope, GroveAst *access) {
    if (!scope || !access || access->kind != AST_FIELD_ACCESS ||
        access->extra.data || access->is_invalid) return false;
    if (!grove_sema_static_base_is_namespace_alias(scope, access->a)) return false;
    grove_diag(scope->c, GROVE_DIAG_ERROR, "E310", access->span,
               "use ':' for module members and '.' only for value fields",
               "module namespace '%.*s' must use '%.*s:%.*s', not '%.*s.%.*s'",
               (int)access->a->name.len, access->a->name.data,
               (int)access->a->name.len, access->a->name.data,
               (int)access->name.len, access->name.data,
               (int)access->a->name.len, access->a->name.data,
               (int)access->name.len, access->name.data);
    access->is_invalid = true;
    return true;
}

/* Generated `format_args` captures own the original placeholder expression in
   `capture->a`.  Fold only values that the normal compile-time evaluator can
   prove pure and constant.  This is a generic AST simplification; calls,
   mutable reads and any deferred generic expression remain untouched. */
static void grove_sema_fold_constant_capture_initializer(Scope *scope, GroveAst *expr, GroveType *type) {
    if (!scope || !expr) return;
    CtValue value = {0};
    if (grove_sema_sema_eval_comptime_value(scope, expr, &value) != CT_EVAL_OK) return;

    GroveSpan span = expr->span;
    memset(expr, 0, sizeof(*expr));
    expr->span = span;
    expr->type = type;
    switch (value.kind) {
        case CT_VALUE_BOOL:
            expr->kind = AST_BOOL;
            expr->flag = value.boolean;
            break;
        case CT_VALUE_INT:
            expr->kind = AST_INT;
            expr->int_value = value.integer;
            break;
        case CT_VALUE_FLOAT:
            expr->kind = AST_FLOAT;
            expr->float_value = value.floating;
            break;
        case CT_VALUE_STRING:
            expr->kind = AST_STRING;
            expr->name = value.string;
            break;
    }
}

GroveType *grove_sema_first_return_type(Scope *scope, GroveAst *n, GroveType *expected) {
    if (!n) return NULL;
    if (n->kind == AST_RETURN) return n->a ? grove_sema_infer_expr_type_expected(scope, n->a, expected) : grove_sema_make_type(scope->c, TYPE_UNIT, n->span);
    if (n->kind == AST_BLOCK || n->kind == AST_IF || n->kind == AST_COMPTIME_IF || n->kind == AST_WHEN) {
        if (n->kind == AST_IF || n->kind == AST_COMPTIME_IF) {
            if (n->kind == AST_COMPTIME_IF) {
                bool take_then = false;
                CtEvalStatus st = grove_sema_sema_eval_comptime_bool(scope, n->a, &take_then);
                if (st == CT_EVAL_OK) return grove_sema_first_return_type(scope, take_then ? n->b : n->c, expected);
            }
            GroveType *a = grove_sema_first_return_type(scope, n->b, expected);
            GroveType *b = grove_sema_first_return_type(scope, n->c, a ? a : expected);
            return a ? a : b;
        }
        for (size_t i = 0; i < n->children.len; ++i) {
            GroveType *r = grove_sema_first_return_type(scope, n->children.items[i], expected);
            if (r) return r;
        }
    }
    return NULL;
}

GroveType *grove_sema_block_trailing_type(Scope *scope, GroveAst *block, GroveType *expected) {
    if (!block || block->kind != AST_BLOCK || block->children.len == 0) return grove_sema_make_type(scope->c, TYPE_UNIT, block ? block->span : (GroveSpan){0});
    GroveAst *last = block->children.items[block->children.len - 1];
    if (last && last->kind == AST_EXPR_STMT && last->flag) return grove_sema_infer_expr_type_expected(scope, last->a, expected);
    if (last && (last->kind == AST_IF || last->kind == AST_COMPTIME_IF || last->kind == AST_WHEN) && last->flag) return grove_sema_infer_expr_type_expected(scope, last, expected);
    return grove_sema_make_type(scope->c, TYPE_UNIT, block->span);
}

GroveType *grove_sema_unit_function_type_from_expected_or_body(Scope *scope, GroveAst *e, GroveType *expected) {
    if (!e || e->kind != AST_UNIT_FN) return NULL;

    /* Unit expressions are often queried more than once. Preserve a resolved
       ABI type rather than rebuilding it and losing explicit return details. */
    GroveType *ft = (e->type && e->type->kind == TYPE_FUNCTION) ? e->type : grove_type(scope->c, TYPE_FUNCTION, e->span);
    GroveType *explicit_ret = (e->type && e->type->kind != TYPE_FUNCTION) ? e->type : NULL;
    GroveType *expected_ret = (expected && expected->kind == TYPE_FUNCTION) ? expected->elem : NULL;
    size_t cap_count = (size_t)e->int_value;

    if (ft->args.len == 0) {
        size_t pi = 0;
        for (size_t i = cap_count; i < e->children.len; ++i, ++pi) {
            GroveAst *p = e->children.items[i];
            if (!p || p->kind != AST_PARAM) continue;
            if (!p->type && expected && expected->kind == TYPE_FUNCTION && pi < expected->args.len) p->type = expected->args.items[pi];
            if (!p->type) {
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E267", p->span,
                          "write the parameter type or pass the unit where a function type is expected",
                          "cannot infer type of unit parameter '%.*s'", (int)p->name.len, p->name.data);
                p->type = grove_sema_make_type(scope->c, TYPE_INVALID, p->span);
            }
            grove_vec_push(&ft->args, p->type);
        }
    } else if (expected && expected->kind == TYPE_FUNCTION) {
        size_t pi = 0;
        for (size_t i = cap_count; i < e->children.len && pi < expected->args.len; ++i, ++pi) {
            GroveAst *p = e->children.items[i];
            if (p && p->kind == AST_PARAM && !p->type) p->type = expected->args.items[pi];
        }
    }

    if (!ft->elem || ft->elem->kind == TYPE_INVALID) {
        ft->elem = explicit_ret ? explicit_ret : expected_ret;
        if (!ft->elem) ft->elem = grove_sema_make_type(scope->c, TYPE_INVALID, e->span);
    }
    e->type = ft;
    return ft;
}

GroveType *grove_sema_infer_expr_type_expected(Scope *scope, GroveAst *e, GroveType *expected) {
    if (!e) return NULL;
    if (e->type && e->kind == AST_CALL && !expected) return e->type;
    switch (e->kind) {
        case AST_INT: return grove_sema_make_type(scope->c, TYPE_I32, e->span);
        case AST_FLOAT: return grove_sema_make_type(scope->c, TYPE_F64, e->span);
        case AST_BOOL: return grove_sema_make_type(scope->c, TYPE_BOOL, e->span);
        case AST_STRING: return grove_sema_make_slice_u8_type(scope->c, e->span);
        case AST_UNIT: return grove_sema_make_type(scope->c, TYPE_UNIT, e->span);
        case AST_UNIT_FN: return grove_sema_unit_function_type_from_expected_or_body(scope, e, expected);
        case AST_WHEN: return e->type;
        case AST_NAME: {
            Sym *sym = grove_sema_lookup_value(scope, e->name);
            if (!sym || !sym->node) return NULL;
            e->c = sym->node;
            e->binding_decl = sym->node;
            if (sym->node->kind == AST_FUNCTION && sym->node->is_local) return sym->node->value_type;
            if (sym->node->kind == AST_STRUCT || sym->node->kind == AST_DATA || sym->node->kind == AST_ENUM) {
                GroveType *t = grove_type(scope->c, TYPE_NAMED, e->span);
                t->name = sym->node->name;
                t->decl = sym->node;
                e->type = t;
                return t;
            }
            if (sym->node->type) return sym->node->type;
            if (sym->node->kind == AST_VAR && sym->node->a) return grove_sema_infer_expr_type(scope, sym->node->a);
            return NULL;
        }
        case AST_CAST: return e->type;
        case AST_STRUCT_LITERAL: return e->type;
        case AST_TUPLE: {
            GroveType *tuple = grove_sema_make_type(scope->c, TYPE_TUPLE, e->span);
            for (size_t i = 0; i < e->children.len; ++i) {
                GroveType *field_expected = expected && expected->kind == TYPE_TUPLE && i < expected->args.len
                    ? expected->args.items[i] : NULL;
                GroveType *field = grove_sema_infer_expr_type_expected(scope, e->children.items[i], field_expected);
                if (!field) return NULL;
                grove_vec_push(&tuple->args, field);
            }
            e->type = tuple;
            return tuple;
        }
        case AST_ARRAY_LITERAL:
        case AST_REPEATED_ARRAY:
            e->type = grove_sema_infer_array_literal_type(scope, e, expected);
            return e->type;
        case AST_NUMERIC_FIELD_ACCESS: {
            if (e->is_invalid) return NULL;
            if (e->type) return e->type;
            GroveType *base = grove_sema_infer_expr_type(scope, e->a);
            e->type = grove_sema_tuple_field_type(scope, e, base);
            if (!e->type) e->is_invalid = true;
            return e->type;
        }
        case AST_FIELD_ACCESS:
        case AST_STATIC_ACCESS: {
            bool static_path = e->kind == AST_STATIC_ACCESS;
            if (e->is_invalid || (!static_path && e->extra.data)) return NULL;
            if (static_path && grove_sema_static_base_is_namespace_alias(scope, e->a)) {
                GroveAst *decl = e->c ? e->c : grove_sema_resolve_namespace_const(scope, e);
                if (!decl) return NULL;
                e->c = decl;
                if (decl->type) { e->type = decl->type; return decl->type; }
                if (decl->a) { e->type = grove_sema_infer_expr_type(scope, decl->a); return e->type; }
                return NULL;
            }
            if (static_path) return NULL;
            GroveType *base = grove_sema_infer_expr_type(scope, e->a);
            GroveType *field = NULL;
            return grove_sema_struct_field_index(scope->c, base, e->name, &field) >= 0 ? field : NULL;
        }
        case AST_INDEX: {
            GroveType *base = grove_sema_infer_expr_type(scope, e->a);
            if (!base) return NULL;
            if (base->kind == TYPE_POINTER || base->kind == TYPE_SLICE || base->kind == TYPE_ARRAY) return base->elem;
            return NULL;
        }
        case AST_CALL: {
            GroveType *callee_ty = grove_sema_infer_expr_type(scope, e->a);
            GroveAst *local_decl = e->a && e->a->kind == AST_NAME
                ? (e->a->binding_decl ? e->a->binding_decl : e->a->c) : NULL;
            /* A non-generic local function is a first-class closure value.
             * A generic local function must instead pass through ordinary call
             * inference so `min<I32>(...)` receives a concrete specialization
             * rather than attempting to call the erased `T -> T` closure. */
            bool generic_local = local_decl && local_decl->kind == AST_FUNCTION &&
                local_decl->is_local && grove_sema_generic_param_count(local_decl) != 0;
            if (callee_ty && callee_ty->kind == TYPE_FUNCTION && !generic_local) return callee_ty->elem;
            if (e->a && e->a->kind == AST_FIELD_ACCESS && grove_str_eq_c(e->a->name, "len") && e->children.len == 0) {
                GroveType *base = grove_sema_infer_expr_type_expected(scope, e->a->a, NULL);
                if (base && (base->kind == TYPE_SLICE || base->kind == TYPE_ARRAY))
                    return grove_sema_make_type(scope->c, TYPE_USIZE, e->span);
            }
            GroveAst *target = NULL;
            GroveType *ret = grove_sema_infer_call_type(scope, e, expected, &target);
            if (ret) e->type = ret;
            if (target) e->c = target;
            return ret;
        }
        case AST_BINARY: {
            if (e->type && e->c) return e->type;
            GroveType *a = grove_sema_infer_expr_type(scope, e->a);
            GroveType *b = grove_sema_infer_expr_type(scope, e->b);
            bool cmp = grove_str_eq_c(e->name, "==") || grove_str_eq_c(e->name, "!=") || grove_str_eq_c(e->name, "<") || grove_str_eq_c(e->name, "<=") || grove_str_eq_c(e->name, ">") || grove_str_eq_c(e->name, ">=");
            if (grove_str_eq_c(e->name, "and") || grove_str_eq_c(e->name, "or")) {
                if (a && b && a->kind == TYPE_BOOL && b->kind == TYPE_BOOL) return grove_sema_make_type(scope->c, TYPE_BOOL, e->span);
            }
            if (cmp && grove_sema_type_is_slice_equality_pair(a, b) &&
                (grove_str_eq_c(e->name, "==") || grove_str_eq_c(e->name, "!="))) {
                return grove_sema_make_type(scope->c, TYPE_BOOL, e->span);
            }
            if ((grove_str_eq_c(e->name, "==") || grove_str_eq_c(e->name, "!=")) &&
                grove_sema_fieldless_enum_equality(scope, a, b)) {
                return grove_sema_make_type(scope->c, TYPE_BOOL, e->span);
            }
            bool pointer_offset =
                ((grove_str_eq_c(e->name, "+") || grove_str_eq_c(e->name, "-")) &&
                 a && a->kind == TYPE_POINTER && grove_sema_type_is_integer(b)) ||
                (grove_str_eq_c(e->name, "+") && b && b->kind == TYPE_POINTER &&
                 grove_sema_type_is_integer(a));
            if (pointer_offset) return a && a->kind == TYPE_POINTER ? a : b;
            if (a && b && grove_sema_type_is_numeric(a) && grove_sema_type_is_numeric(b)) {
                if (cmp) return grove_sema_make_type(scope->c, TYPE_BOOL, e->span);
                if (a->kind == TYPE_F64 || b->kind == TYPE_F64) return grove_sema_make_type(scope->c, TYPE_F64, e->span);
                if (a->kind == TYPE_F32 || b->kind == TYPE_F32) return grove_sema_make_type(scope->c, TYPE_F32, e->span);
                if (a->kind == TYPE_I128 || b->kind == TYPE_I128 || a->kind == TYPE_U128 || b->kind == TYPE_U128) return grove_sema_make_type(scope->c, TYPE_I128, e->span);
                return grove_sema_make_type(scope->c, TYPE_I32, e->span);
            }
            GroveType *op_ret = grove_sema_infer_operator_method_type(scope, e, NULL);
            if (op_ret) return op_ret;
            if (cmp) return grove_sema_make_type(scope->c, TYPE_BOOL, e->span);
            return a;
        }
        case AST_UNARY:
            if (grove_str_eq_c(e->name, "not")) return grove_sema_make_type(scope->c, TYPE_BOOL, e->span);
            if (grove_str_eq_c(e->name, "&")) { GroveType *p = grove_sema_make_type(scope->c, TYPE_POINTER, e->span); p->elem = grove_sema_infer_expr_type(scope, e->a); return p; }
            if (grove_str_eq_c(e->name, "*")) { GroveType *p = grove_sema_infer_expr_type(scope, e->a); return p && p->kind == TYPE_POINTER ? p->elem : NULL; }
            return grove_sema_infer_expr_type(scope, e->a);
        case AST_TRY:
            return e->type;
        case AST_TERNARY: {
            GroveType *then_type = grove_sema_infer_expr_type_expected(scope, e->b, expected);
            GroveType *else_type = grove_sema_infer_expr_type_expected(scope, e->c, then_type ? then_type : expected);
            GroveType *out = then_type ? then_type : else_type;
            e->type = out;
            return out;
        }
        case AST_IF:
        case AST_COMPTIME_IF: {
            if (e->kind == AST_COMPTIME_IF) {
                bool take_then = false;
                CtEvalStatus st = grove_sema_sema_eval_comptime_bool(scope, e->a, &take_then);
                if (st == CT_EVAL_OK) {
                    GroveType *out = grove_sema_block_trailing_type(scope, take_then ? e->b : e->c, expected);
                    e->type = out;
                    return out;
                }
            }
            GroveType *tt = grove_sema_block_trailing_type(scope, e->b, expected);
            GroveType *et = grove_sema_block_trailing_type(scope, e->c, tt ? tt : expected);
            GroveType *out = (tt && et && grove_sema_types_compatible(et, NULL, tt)) ? tt : (tt ? tt : et);
            e->type = out;
            return out;
        }
        default:
            return NULL;
    }
}

GroveType *grove_sema_infer_expr_type(Scope *scope, GroveAst *e) {
    return grove_sema_infer_expr_type_expected(scope, e, NULL);
}

bool grove_sema_callable_name_exists(Scope *scope, GroveAst *call) {
    CallInfo info = grove_sema_analyze_call(scope, call);
    for (size_t mi = 0; mi < scope->c->modules.len; ++mi) {
        GroveAst *m = scope->c->modules.items[mi];
        for (size_t i = 0; i < m->children.len; ++i) {
            GroveAst *fn = m->children.items[i];
            if (fn->kind != AST_FUNCTION || !grove_str_eq(fn->name, info.name) || grove_sema_function_is_macro(fn) || !grove_sema_decl_visible_from(scope, fn)) continue;
            if (!info.has_recv && !info.namespace_call && grove_sema_declaration_scope_distance(scope, fn) < 0) continue;
            if (info.namespace_call && !grove_sema_module_matches_use_path(m, info.namespace_path)) continue;
            if (info.has_recv) {
                if (fn->extra.data && grove_sema_receiver_matches(scope, fn->extra, info.recv_type) && fn->flag == info.instance) return true;
            } else if (!fn->extra.data) {
                return true;
            }
        }
    }
    if (call && call->a && call->a->kind == AST_STATIC_ACCESS && info.has_recv && grove_sema_find_enum_variant(scope->c, info.recv, info.name)) return true;
    return false;
}

bool grove_sema_expr_is_lvalue(GroveAst *e) {
    if (!e) return false;
    switch (e->kind) {
        case AST_NAME:
            return true;
        case AST_FIELD_ACCESS:
        case AST_NUMERIC_FIELD_ACCESS:
            return grove_sema_expr_is_lvalue(e->a);
        case AST_INDEX:
            return grove_sema_expr_is_lvalue(e->a);
        case AST_UNARY:
            /* Raw pointer dereference is an lvalue. The pointer value itself may
               come from immutable storage, but the pointed-to memory is not the
               binding. */
            return grove_str_eq_c(e->name, "*");
        default:
            return false;
    }
}

Sym *grove_sema_root_binding_for_lvalue(Scope *scope, GroveAst *e) {
    if (!scope || !e) return NULL;
    switch (e->kind) {
        case AST_NAME:
            return grove_sema_lookup_value(scope, e->name);
        case AST_FIELD_ACCESS:
        case AST_NUMERIC_FIELD_ACCESS:
            return grove_sema_root_binding_for_lvalue(scope, e->a);
        case AST_INDEX:
            return grove_sema_root_binding_for_lvalue(scope, e->a);
        default:
            return NULL;
    }
}

bool grove_sema_lvalue_roots_in_immutable_binding(Scope *scope, GroveAst *e, GroveStr *out_name) {
    Sym *sym = grove_sema_root_binding_for_lvalue(scope, e);
    if (!sym || !sym->immutable) return false;
    if (out_name) *out_name = sym->name;
    return true;
}

void grove_sema_check_match_exhaustive(Scope *scope, GroveAst *m) {
    GroveType *mt = grove_sema_infer_expr_type(scope, m->a);
    if (!mt || (mt->kind != TYPE_NAMED && mt->kind != TYPE_GENERIC)) return;
    GroveAst *en = grove_sema_find_enum_decl(scope->c, mt->name);
    if (!en) return;
    bool wildcard = false;
    bool seen[256] = {0};
    for (size_t ai = 0; ai < m->children.len; ++ai) {
        GroveAst *arm = m->children.items[ai];
        GroveAst *pat = arm->a;
        if (pat && pat->kind == AST_PATTERN_WILDCARD) { wildcard = true; continue; }
        if (pat && pat->kind == AST_CALL && pat->a && pat->a->kind == AST_STATIC_ACCESS) {
            GroveStr ename = grove_sema_recv_name_from_static_base(pat->a->a);
            if (!grove_str_eq(ename, en->name)) continue;
            size_t idx = 0;
            for (size_t vi = 0; vi < en->children.len; ++vi) {
                GroveAst *v = en->children.items[vi];
                if (v->kind != AST_VARIANT) continue;
                if (grove_str_eq(v->name, pat->a->name) && idx < 256) seen[idx] = true;
                idx++;
            }
        }
    }
    if (wildcard) return;
    size_t idx = 0;
    bool missing = false;
    for (size_t vi = 0; vi < en->children.len; ++vi) {
        GroveAst *v = en->children.items[vi];
        if (v->kind != AST_VARIANT) continue;
        if (idx < 256 && !seen[idx]) {
            if (!missing) {
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E255", m->span, "cover every enum variant or add a '_' arm",
                          "non-exhaustive match for enum %.*s", (int)en->name.len, en->name.data);
                missing = true;
            }
            grove_diag(scope->c, GROVE_DIAG_NOTE, "N255", v->span, "add an arm for this variant",
                      "missing variant %.*s:%.*s()", (int)en->name.len, en->name.data, (int)v->name.len, v->name.data);
        }
        idx++;
    }
}

static bool grove_sema_fieldless_enum_equality(Scope *scope, GroveType *left, GroveType *right) {
    if (!scope || !left || !right || !grove_sema_type_same(left, right)) return false;
    if (!(left->kind == TYPE_NAMED || left->kind == TYPE_GENERIC)) return false;
    GroveAst *en = grove_sema_find_enum_decl_visible(scope, left->name);
    if (!en) return false;
    for (size_t i = 0; i < en->children.len; ++i) {
        GroveAst *variant = en->children.items[i];
        if (variant && variant->kind == AST_VARIANT && variant->children.len != 0) return false;
    }
    return true;
}

void grove_sema_sema_expr(Scope *scope, GroveAst *e) {
    if (!e) return;
    switch (e->kind) {
        case AST_NAME: {
            Sym *sym = grove_sema_lookup_value(scope, e->name);
            if (sym && sym->node) { e->c = sym->node; e->binding_decl = sym->node; grove_sema_emit_decl_use_annotations(scope, sym->node, e->span); }
            if (!sym && !grove_str_eq_c(e->name, "self") && !grove_sema_compiler_has_toplevel(scope, e->name, AST_STRUCT, AST_ENUM) && !grove_sema_compiler_has_toplevel(scope, e->name, AST_FUNCTION, AST_FUNCTION)) {
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E203", e->span, "declare it with var, const, a parameter, or a top-level item", "unknown name '%.*s'", (int)e->name.len, e->name.data);
            }
            break;
        }
        case AST_TRY:
            grove_sema_try_expr(scope, e);
            break;
        case AST_TERNARY: {
            grove_sema_sema_expr(scope, e->a);
            grove_sema_sema_expr(scope, e->b);
            grove_sema_sema_expr(scope, e->c);
            GroveType *condition = grove_sema_infer_expr_type(scope, e->a);
            GroveType *then_type = grove_sema_infer_expr_type(scope, e->b);
            GroveType *else_type = grove_sema_infer_expr_type(scope, e->c);
            if (condition && condition->kind != TYPE_BOOL) {
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E341", e->a->span,
                           "use a Bool condition before '?'", "ternary condition is not Bool");
            }
            if (then_type && else_type && !grove_sema_types_compatible(then_type, e->b, else_type)) {
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E342", e->span,
                           "make both ternary branches produce compatible values", "ternary branches have incompatible types");
            }
            e->type = then_type ? then_type : else_type;
            break;
        }
        case AST_BINARY: {
            grove_sema_sema_expr(scope, e->a); grove_sema_sema_expr(scope, e->b);
            GroveType *a = grove_sema_infer_expr_type(scope, e->a);
            GroveType *b = grove_sema_infer_expr_type(scope, e->b);
            bool arithmetic = grove_str_eq_c(e->name, "+") || grove_str_eq_c(e->name, "-") || grove_str_eq_c(e->name, "*") || grove_str_eq_c(e->name, "/") || grove_str_eq_c(e->name, "%") || grove_str_eq_c(e->name, "^") || grove_str_eq_c(e->name, "<<") || grove_str_eq_c(e->name, ">>") || grove_str_eq_c(e->name, "&") || grove_str_eq_c(e->name, "|");
            bool compare = grove_str_eq_c(e->name, "==") || grove_str_eq_c(e->name, "!=") || grove_str_eq_c(e->name, "<") || grove_str_eq_c(e->name, "<=") || grove_str_eq_c(e->name, ">") || grove_str_eq_c(e->name, ">=");
            bool logic = grove_str_eq_c(e->name, "and") || grove_str_eq_c(e->name, "or");
            if (arithmetic && a && b && grove_sema_type_is_numeric_semantic(scope, a) && grove_sema_type_is_numeric_semantic(scope, b)) break;
            /* Raw pointer offset is a core language operation, independent of
               any library trait: `*T ± integer` and `integer + *T` preserve
               the pointer type and scale by T.  It is deliberately defined by
               type categories rather than by a list of pointee/offset types. */
            bool pointer_offset =
                ((grove_str_eq_c(e->name, "+") || grove_str_eq_c(e->name, "-")) &&
                 a && a->kind == TYPE_POINTER && grove_sema_type_is_integer(b)) ||
                (grove_str_eq_c(e->name, "+") && b && b->kind == TYPE_POINTER &&
                 grove_sema_type_is_integer(a));
            if (pointer_offset) break;
            if (compare && a && b && (grove_sema_type_is_numeric_semantic(scope, a) || a->kind == TYPE_BOOL) && (grove_sema_type_is_numeric_semantic(scope, b) || b->kind == TYPE_BOOL)) {
                e->type = grove_sema_make_type(scope->c, TYPE_BOOL, e->span);
                break;
            }
            /* Slice equality is a first-class structural operation.  It is
               defined for matching slice element types and is not related to
               the stdlib String layout. */
            if (a && b && grove_sema_type_is_slice_equality_pair(a, b) &&
                (grove_str_eq_c(e->name, "==") || grove_str_eq_c(e->name, "!="))) {
                e->type = grove_sema_make_type(scope->c, TYPE_BOOL, e->span);
                break;
            }
            /* Tag-only enums have value equality by construction. Payload
               enums stay explicit: users can define `==` with the equality
               semantics they want for their payloads. */
            if (a && b && (grove_str_eq_c(e->name, "==") || grove_str_eq_c(e->name, "!=")) &&
                grove_sema_fieldless_enum_equality(scope, a, b)) {
                e->type = grove_sema_make_type(scope->c, TYPE_BOOL, e->span);
                break;
            }
            if (logic && a && b && a->kind == TYPE_BOOL && b->kind == TYPE_BOOL) {
                e->type = grove_sema_make_type(scope->c, TYPE_BOOL, e->span);
                break;
            }
            if ((arithmetic || compare || logic) && a && b) {
                GroveAst *target = NULL;
                GroveType *ret = grove_sema_infer_operator_method_type(scope, e, &target);
                if (ret && target) { grove_sema_emit_decl_use_annotations(scope, target, e->span); break; }
                grove_sema_diag_operator_not_defined(scope, e, a, b);
            }
            break;
        }
        case AST_RANGE:
            grove_sema_sema_expr(scope, e->a);
            if (e->b) grove_sema_sema_expr(scope, e->b);
            if (e->c) grove_sema_sema_expr(scope, e->c);
            break;
        case AST_UNARY:
            if (grove_str_eq_c(e->name, "$") || grove_str_eq_c(e->name, "#")) {
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E262", e->span, "macro capture syntax is only valid inside a macro replacement", "macro capture escaped into runtime code");
                break;
            }
            grove_sema_sema_expr(scope, e->a); break;
        case AST_CALL:
            grove_sema_sema_call(scope, e); break;
        case AST_NUMERIC_FIELD_ACCESS:
            grove_sema_sema_expr(scope, e->a);
            e->type = grove_sema_tuple_field_type(scope, e, grove_sema_infer_expr_type(scope, e->a));
            /* Keep a failed field lookup as a failed semantic node.  Variable
               inference queries the initializer again; without this marker a
               single bad `.N` access would emit the same diagnostic twice. */
            if (!e->type) e->is_invalid = true;
            break;
        case AST_FIELD_ACCESS: {
            if (e->extra.data || e->is_invalid) break;
            if (grove_sema_reject_dot_namespace_access(scope, e)) break;
            grove_sema_sema_expr(scope, e->a);
            GroveType *base = grove_sema_infer_expr_type(scope, e->a);
            GroveType *field = NULL;
            if (base && grove_sema_struct_field_index(scope->c, base, e->name, &field) < 0) {
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E232", e->span, "field access requires a known field on the value type", "unknown field '%.*s'", (int)e->name.len, e->name.data);
            } else if (base && (base->kind == TYPE_NAMED || base->kind == TYPE_GENERIC)) {
                grove_sema_check_field_visibility(scope, base, e->name, e->span, false, e->a);
            }
            break;
        }
        case AST_STATIC_ACCESS: {
            if (e->a && e->a->kind == AST_NAME) {
                Sym *sym = grove_sema_lookup_static_base(scope, e->a->name);
                if (sym && grove_sema_is_namespace_alias(sym->node)) {
                    GroveAst *decl = grove_sema_resolve_namespace_const(scope, e);
                    if (!decl) {
                        grove_diag(scope->c, GROVE_DIAG_ERROR, "E308", e->span,
                                  "export a const from the imported module or use a value declared in scope",
                                  "namespace '%.*s' has no public constant '%.*s'",
                                  (int)e->a->name.len, e->a->name.data,
                                  (int)e->name.len, e->name.data);
                    } else {
                        e->c = decl;
                        e->type = decl->type ? decl->type :
                                  (decl->a ? grove_sema_infer_expr_type(scope, decl->a) : NULL);
                    }
                    break;
                }
            }
            grove_sema_sema_expr(scope, e->a);
            break;
        }
        case AST_INDEX: {
            grove_sema_sema_expr(scope, e->a); grove_sema_sema_expr(scope, e->b);
            GroveType *base = grove_sema_infer_expr_type(scope, e->a);
            if (!base || (base->kind != TYPE_POINTER && base->kind != TYPE_SLICE && base->kind != TYPE_ARRAY)) {
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E346", e->span,
                           "index a pointer, slice, or fixed array", "indexing requires an indexable value");
            } else {
                grove_sema_check_array_index(scope, e, base);
            }
            break;
        }
        case AST_CAST:
            grove_sema_sema_expr(scope, e->a);
            if (!grove_sema_type_exists(scope, e->type)) grove_diag(scope->c, GROVE_DIAG_ERROR, "E204", e->span, "check the target type name", "unknown type in cast");
            break;
        case AST_STRUCT_LITERAL: {
            for (size_t i = 0; i < e->children.len; ++i) {
                GroveAst *f = e->children.items[i];
                GroveAst *value = f->a ? f->a : f;
                if (value && value->ephemeral_format_args && !e->ephemeral_format_args)
                    grove_diag(scope->c, GROVE_DIAG_ERROR, "E269", value->span, "pass fmt.format_args(...) directly to a formatting sink", "fmt.FormatArgs cannot be stored in a struct field");
                grove_sema_sema_expr(scope, value);
            }
            if (!e->type || !grove_sema_type_exists(scope, e->type)) {
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E205", e->span, "struct literal type must be declared after '}'", "unknown struct literal type");
                break;
            }
            GroveAst *st = e->type->decl ? e->type->decl : grove_sema_find_struct_decl(scope->c, e->type->name);
            if (st) {
                for (size_t fi = 0; fi < st->children.len; ++fi) {
                    GroveAst *decl = st->children.items[fi];
                    if (decl->kind != AST_FIELD) continue;
                    bool found = false;
                    for (size_t vi = 0; vi < e->children.len; ++vi) {
                        GroveAst *lit = e->children.items[vi];
                        if (lit->kind == AST_FIELD && grove_str_eq(lit->name, decl->name)) found = true;
                    }
                    if (!found) grove_diag(scope->c, GROVE_DIAG_ERROR, "E233", e->span, "initialize every field in the struct literal", "missing field '%.*s' in struct literal", (int)decl->name.len, decl->name.data);
                }
                for (size_t vi = 0; vi < e->children.len; ++vi) {
                    GroveAst *lit = e->children.items[vi];
                    GroveType *field_ty = NULL;
                    if (lit->kind == AST_FIELD && grove_sema_struct_field_index(scope->c, e->type, lit->name, &field_ty) < 0) {
                        grove_diag(scope->c, GROVE_DIAG_ERROR, "E234", lit->span, "remove the field or declare it in the struct", "unknown field '%.*s' in struct literal", (int)lit->name.len, lit->name.data);
                    } else if (lit->kind == AST_FIELD) {
                        grove_sema_check_field_visibility(scope, e->type, lit->name, lit->span, true, NULL);
                        if (!grove_sema_types_compatible(grove_sema_infer_expr_type(scope, lit->a), lit->a, field_ty)) {
                            grove_diag(scope->c, GROVE_DIAG_ERROR, "E235", lit->span, "use a compatible value or cast explicitly", "field '%.*s' has incompatible value type", (int)lit->name.len, lit->name.data);
                        }
                    }
                }
            }
            break;
        }
        case AST_TUPLE:
        case AST_ARRAY_LITERAL:
            for (size_t i = 0; i < e->children.len; ++i) {
                GroveAst *item = e->children.items[i];
                if (item && item->ephemeral_format_args)
                    grove_diag(scope->c, GROVE_DIAG_ERROR, "E269", item->span, "pass fmt.format_args(...) directly to a formatting sink", "fmt.FormatArgs cannot be inserted into a container");
                grove_sema_sema_expr(scope, item);
            }
            break;
        case AST_REPEATED_ARRAY:
            if (e->a && e->a->ephemeral_format_args)
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E269", e->a->span, "pass fmt.format_args(...) directly to a formatting sink", "fmt.FormatArgs cannot be inserted into a container");
            grove_sema_sema_expr(scope, e->a);
            grove_sema_sema_expr(scope, e->b);
            break;
        case AST_IF:
            grove_sema_sema_expr(scope, e->a);
            grove_sema_sema_stmt(scope, e->b);
            grove_sema_sema_stmt(scope, e->c);
            if (e->flag && !e->c) grove_diag(scope->c, GROVE_DIAG_ERROR, "E127", e->span, "if expressions must produce a value on every path", "if expression requires else branch");
            break;
        case AST_COMPTIME_IF:
            grove_sema_sema_comptime_if(scope, e, e->flag);
            break;
        case AST_WHEN:
            grove_sema_sema_stmt(scope, e);
            break;
        case AST_UNIT_FN: {
            GroveType *ft = grove_sema_unit_function_type_from_expected_or_body(scope, e, e->type && e->type->kind == TYPE_FUNCTION ? e->type : NULL);
            size_t cap_count = (size_t)e->int_value;
            Scope inner = { scope->c, {0}, scope, ft ? ft->elem : NULL, grove_str("<unit>"), {0}, scope->strict, scope->module, 0 };
            for (size_t i = 0; i < cap_count && i < e->children.len; ++i) {
                GroveAst *cap = e->children.items[i];
                if (!cap) continue;
                if (cap->a) {
                    /* Expression-backed captures are initialized in the outer
                       frame.  They are not lexical captures by name, which is
                       what lets generated formatting carry arbitrary calls,
                       operators and method chains safely into its renderer. */
                    grove_sema_sema_expr(scope, cap->a);
                    if (!cap->type) cap->type = grove_sema_infer_expr_type(scope, cap->a);
                    /* Preserve the resolved concrete type on the original expression
                       as well as on the generated capture.  The backend lowers the
                       original AST in the caller frame; it must never have to rerun
                       lexical inference after macro expansion. */
                    if (cap->type && !cap->a->type) cap->a->type = cap->type;
                    grove_sema_fold_constant_capture_initializer(scope, cap->a, cap->type);
                    if (!cap->type) {
                        grove_diag(scope->c, GROVE_DIAG_ERROR, "E268", cap->span,
                                   "use an expression with a known Grove type", "cannot infer generated capture type");
                        continue;
                    }
                    grove_sema_define(&inner, cap, true);
                    continue;
                }
                Sym *sym = grove_sema_lookup_value(scope, cap->name);
                if (!sym) {
                    grove_diag(scope->c, GROVE_DIAG_ERROR, "E268", cap->span, "capture a binding that exists in the outer scope", "unknown capture '%.*s'", (int)cap->name.len, cap->name.data);
                    continue;
                }
                /* Define the capture node itself in the nested scope.  A
                   transient synthetic binding would become the resolved target
                   on a later semantic pass, making generic free-variable
                   collection see the same source binding as a new capture.
                   The capture parameter is the real closure-local binding. */
                GroveAst *outer_decl = cap->binding_decl ? cap->binding_decl : sym->node;
                /* Capture origin is immutable semantic identity.  A unit can
                   be checked more than once while macro output is normalized;
                   never replace the original outer declaration with a
                   closure-local capture from a later pass. */
                cap->binding_decl = outer_decl;
                cap->c = outer_decl;
                if (!cap->type) cap->type = outer_decl ? outer_decl->type : NULL;
                if (!cap->type && outer_decl && outer_decl->kind == AST_VAR && outer_decl->a)
                    cap->type = grove_sema_infer_expr_type(scope, outer_decl->a);
                grove_sema_define(&inner, cap, !cap->flag);
                if (cap->flag && sym->immutable) grove_diag(scope->c, GROVE_DIAG_ERROR, "E207", cap->span, "capture with [name] or make the outer binding var", "cannot mutably capture immutable binding '%.*s'", (int)cap->name.len, cap->name.data);
            }
            for (size_t i = cap_count; i < e->children.len; ++i) {
                GroveAst *param = e->children.items[i];
                if (!param || param->kind != AST_PARAM) continue;
                if (param->a && param->a->kind == AST_TUPLE_PATTERN) {
                    /* Unit functions use the same parameter pattern semantics as
                       named functions: the annotation supplied by the parser is
                       the source of the field types. */
                    (void)grove_sema_bind_tuple_pattern(&inner, param->a, param->type, false);
                } else {
                    grove_sema_define(&inner, param, param->is_const_param);
                }
            }
            if (ft && ft->elem && ft->elem->kind == TYPE_INVALID) {
                GroveType *rt = grove_sema_first_return_type(&inner, e->a, NULL);
                if (!rt) rt = grove_sema_block_trailing_type(&inner, e->a, NULL);
                if (!rt) rt = grove_sema_make_type(scope->c, TYPE_UNIT, e->span);
                ft->elem = rt;
                e->type = ft;
                inner.return_type = rt;
            }
            grove_sema_sema_stmt(&inner, e->a);
            /* Units are lexical functions too.  Run the same free-binding
               collection used by named local functions after the body has
               resolved, so ordinary closures and compiler-generated format
               renderers share exactly one capture model. */
            grove_sema_collect_local_captures_walk(scope, e, e->a);
            break;
        }
        default:
            for (size_t i = 0; i < e->children.len; ++i) grove_sema_sema_expr(scope, e->children.items[i]);
            grove_sema_sema_expr(scope, e->a); grove_sema_sema_expr(scope, e->b); grove_sema_sema_expr(scope, e->c);
            break;
    }
}
