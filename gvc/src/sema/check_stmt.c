#include "sema_internal.h"

bool grove_sema_stmt_guarantees_return(GroveAst *s) {
    if (!s) return false;
    if (s->kind == AST_RETURN) return true;
    /* Open ranges have no exit edge in Grove 1.0 (there is no break statement),
       so they cannot fall through to a missing return. */
    if (s->kind == AST_FOR && s->a && s->a->kind == AST_RANGE && !s->a->b) return true;
    if (s->kind == AST_BLOCK) {
        for (size_t i = s->children.len; i > 0; --i) if (grove_sema_stmt_guarantees_return(s->children.items[i - 1])) return true;
        return false;
    }
    if ((s->kind == AST_IF || s->kind == AST_COMPTIME_IF) && s->b && s->c) return grove_sema_stmt_guarantees_return(s->b) && grove_sema_stmt_guarantees_return(s->c);
    /* A match expression used as a statement has no fallthrough when every
       written arm returns.  Exhaustiveness remains a separate semantic
       responsibility; this rule only preserves the control-flow fact that
       each reachable arm terminates. */
    if (s->kind == AST_MATCH) {
        if (!s->children.len) return false;
        for (size_t i = 0; i < s->children.len; ++i) {
            GroveAst *arm = s->children.items[i];
            if (!arm || !arm->b || !grove_sema_stmt_guarantees_return(arm->b)) return false;
        }
        return true;
    }
    return false;
}

void grove_sema_register_local_decl(Scope *scope, GroveAst *node) {
    if (!scope || !node || !node->is_local) return;
    if (!node->local_id) node->local_id = ++scope->c->next_local_decl_id;
    if (node->local_registered) return;
    node->local_registered = true;
    if (scope->module) grove_vec_push(&scope->module->children, node);
}

/* `c` is overloaded in the AST.  It is structural only for if/else and
   stepped ranges; after resolution it is a non-owning declaration edge for
   names, calls, operators, member access and declarations. Capture analysis
   must never follow those semantic backlinks. */
static bool grove_sema_ast_has_structural_c(const GroveAst *n) {
    if (!n) return false;
    return n->kind == AST_IF || n->kind == AST_COMPTIME_IF || n->kind == AST_RANGE;
}

bool grove_sema_node_in_function_body(GroveAst *fn, GroveAst *want, GroveAst *n) {
    if (!n) return false;
    if (n == want) return true;
    /* A nested closure owns its own parameters and locals.  Traversing into it
       would incorrectly make those names look owned by the enclosing closure. */
    if ((n->kind == AST_FUNCTION || n->kind == AST_UNIT_FN) && n != fn) return false;
    if (grove_sema_node_in_function_body(fn, want, n->a) ||
        grove_sema_node_in_function_body(fn, want, n->b) ||
        (grove_sema_ast_has_structural_c(n) && grove_sema_node_in_function_body(fn, want, n->c))) return true;
    for (size_t i = 0; i < n->children.len; ++i)
        if (grove_sema_node_in_function_body(fn, want, n->children.items[i])) return true;
    return false;
}

bool grove_sema_local_function_owns_binding(GroveAst *fn, GroveAst *decl) {
    if (!fn || !decl) return false;
    for (size_t i = 0; i < fn->children.len; ++i)
        /* Captures are closure-local bindings too. They must count as owned
           on subsequent semantic passes, otherwise the same outer name is
           appended repeatedly to the environment. */
        if (fn->children.items[i] == decl && decl->kind == AST_PARAM) return true;
    return fn->a && grove_sema_node_in_function_body(fn, decl, fn->a);
}

bool grove_sema_module_directly_owns_decl(Scope *scope, GroveAst *decl) {
    if (!scope || !scope->module || !decl) return false;
    for (size_t i = 0; i < scope->module->children.len; ++i)
        if (scope->module->children.items[i] == decl) return !decl->is_local;
    return false;
}

GroveType *grove_sema_local_function_value_type(Scope *scope, GroveAst *fn) {
    if (!scope || !fn) return NULL;
    if (fn->value_type) return fn->value_type;
    GroveType *ft = grove_type(scope->c, TYPE_FUNCTION, fn->span);
    for (size_t i = 0; i < fn->children.len; ++i) {
        GroveAst *p = fn->children.items[i];
        if (!grove_sema_is_value_param_node(p)) continue;
        if (p->type) grove_vec_push(&ft->args, p->type);
    }
    ft->elem = fn->type;
    fn->value_type = ft;
    return ft;
}

bool grove_sema_capture_already_recorded(GroveAst *fn, GroveAst *decl) {
    for (size_t i = 0; fn && i < fn->children.len; ++i) {
        GroveAst *p = fn->children.items[i];
        /* A capture owns a permanent source-binding edge. `c` is reused by
           older semantic passes, so it is not stable enough to identify the
           source declaration after nested units have been checked. */
        if (p && p->is_capture &&
            (p->binding_decl ? p->binding_decl : p->c) == decl) return true;
    }
    return false;
}

/* A closure environment stores either a stable address (when the nested
   function must observe or mutate the caller binding) or an ordinary copied
   value.  This is a property of the declaration/storage model, not of the
   spelling that introduced the closure.

   In particular, compiler-generated captures with an initializer are already
   materialized in the parent frame.  They have no caller-owned mutable slot to
   borrow, even though the common AST representation for closure parameters is
   AST_PARAM.  Recapturing one by reference would both violate its immutable
   binding contract and make nested generated closures depend on an incidental
   AST kind. */
static bool grove_sema_capture_requires_indirect_storage(const GroveAst *decl) {
    if (!decl) return false;
    if (decl->kind == AST_FUNCTION) return true;
    if (decl->is_capture && decl->a) return false;
    if (decl->kind == AST_PARAM) return !decl->is_const_param;
    if (decl->kind == AST_VAR) return !decl->flag;
    return false;
}

void grove_sema_record_local_capture(Scope *scope, GroveAst *fn, GroveAst *decl, GroveSpan span) {
    if (!scope || !fn || !decl || grove_sema_capture_already_recorded(fn, decl)) return;
    /* Namespace aliases are compile-time module paths, never runtime closure
       state. Their normal call/constant resolution remains outside the unit. */
    if (grove_sema_is_namespace_alias(decl)) return;
    if (decl->kind != AST_VAR && decl->kind != AST_PARAM && decl->kind != AST_FUNCTION) return;
    if (grove_sema_module_directly_owns_decl(scope, decl)) return; /* constants/functions at module scope are symbols, not closure state */

    GroveAst *cap = grove_ast(scope->c, AST_PARAM, span);
    cap->name = decl->name;
    cap->is_capture = true;
    /* Keep the declaration selected at the capture site separately from
       semantic links reused later by method/call resolution.  The backend
       uses this edge to bind an environment field structurally, never by
       comparing source spellings. */
    cap->binding_decl = decl;
    cap->c = decl;
    if (decl->kind == AST_FUNCTION) {
        cap->type = decl->value_type;
    } else {
        cap->type = decl->type;
    }
    /* Capture mode is derived from storage semantics in one place.  This
       applies equally to handwritten nested functions and generated units. */
    cap->flag = grove_sema_capture_requires_indirect_storage(decl);
    if (!cap->type) {
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E273", span,
                  "give the captured binding a concrete type before using it in a nested function",
                  "cannot determine capture type for '%.*s'", (int)cap->name.len, cap->name.data);
        return;
    }

    if (fn->kind == AST_UNIT_FN) {
        /* Unit ABI parameters begin immediately after the hidden environment
           fields. Preserve that layout even when captures are discovered only
           after the body has been resolved. */
        size_t insert_at = (size_t)fn->int_value;
        if (insert_at > fn->children.len) insert_at = fn->children.len;
        grove_vec_push(&fn->children, cap);
        if (insert_at + 1 < fn->children.len) {
            memmove(&fn->children.items[insert_at + 1],
                    &fn->children.items[insert_at],
                    (fn->children.len - insert_at - 1) * sizeof(fn->children.items[0]));
            fn->children.items[insert_at] = cap;
        }
        fn->int_value++;
    } else {
        grove_vec_push(&fn->children, cap);
    }
}

/* A child closure's environment is initialized in the parent frame.  Its
   body owns its own lexical names and must not be walked here, but each
   capture initializer/source binding is a real dependency of the parent.
   Propagating these declaration edges is what makes arbitrarily nested
   closures, including format renderers inside user units, compositional. */
static void grove_sema_collect_nested_capture_dependencies(Scope *scope, GroveAst *parent, GroveAst *child) {
    if (!scope || !parent || !child) return;
    for (size_t i = 0; i < child->children.len; ++i) {
        GroveAst *cap = child->children.items[i];
        if (!cap || !cap->is_capture) continue;
        if (cap->a) {
            grove_sema_collect_local_captures_walk(scope, parent, cap->a);
            continue;
        }
        GroveAst *origin = cap->binding_decl ? cap->binding_decl : cap->c;
        if (origin && !grove_sema_local_function_owns_binding(parent, origin))
            grove_sema_record_local_capture(scope, parent, origin, cap->span);
    }
}

void grove_sema_collect_local_captures_walk(Scope *scope, GroveAst *fn, GroveAst *n) {
    if (!n) return;
    /* A nested closure has an independent body, but constructing it happens
       in this frame. Carry its environment dependencies outward before
       stopping the walk at the lexical boundary. */
    if ((n->kind == AST_FUNCTION || n->kind == AST_UNIT_FN) && n != fn) {
        grove_sema_collect_nested_capture_dependencies(scope, fn, n);
        return;
    }
    if (n->kind == AST_NAME) {
        GroveAst *decl = n->binding_decl ? n->binding_decl : n->c;
        if (decl && !grove_sema_local_function_owns_binding(fn, decl))
            grove_sema_record_local_capture(scope, fn, decl, n->span);
    }
    /* A selected local declaration stored on a call is not an AST child.
       Capture its closure slot explicitly; this is required for static local
       methods (`z:abc()`) and mutual recursion, where the callee syntax may
       mention only a receiver type rather than the function binding name. */
    if (n->kind == AST_CALL && n->c && n->c->kind == AST_FUNCTION && n->c->is_local &&
        !grove_sema_local_function_owns_binding(fn, n->c))
        grove_sema_record_local_capture(scope, fn, n->c, n->span);
    grove_sema_collect_local_captures_walk(scope, fn, n->a);
    grove_sema_collect_local_captures_walk(scope, fn, n->b);
    if (grove_sema_ast_has_structural_c(n))
        grove_sema_collect_local_captures_walk(scope, fn, n->c);
    for (size_t i = 0; i < n->children.len; ++i)
        grove_sema_collect_local_captures_walk(scope, fn, n->children.items[i]);
}

void grove_sema_resolve_local_method_receiver(Scope *scope, GroveAst *fn) {
    if (!scope || !fn || !fn->extra.data) return;
    Sym *sym = grove_sema_lookup_type(scope, fn->extra);
    if (sym && sym->node && (sym->node->kind == AST_STRUCT || sym->node->kind == AST_DATA || sym->node->kind == AST_ENUM))
        fn->receiver_decl = sym->node;
}

void grove_sema_sema_local_function(Scope *scope, GroveAst *fn) {
    if (!scope || !fn) return;
    if (fn->is_export || fn->is_extern || fn->is_pub) {
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E274", fn->span,
                  "local functions are lexical values; remove pub, extern, or export",
                  "local function '%.*s' cannot have linkage or visibility modifiers",
                  (int)fn->name.len, fn->name.data);
    }
    grove_sema_resolve_local_method_receiver(scope, fn);
    grove_sema_ensure_implicit_method_param_types(scope, fn);
    GroveType *ft = grove_sema_local_function_value_type(scope, fn);
    Scope inner = { scope->c, {0}, scope, fn->type, fn->name, fn->extra, scope->strict, scope->module, 0 };
    inner.warning_suppression = scope->warning_suppression | grove_sema_warning_mask_for_node(fn);
    for (size_t i = 0; i < fn->children.len; ++i) {
        GroveAst *p = fn->children.items[i];
        if (grove_sema_is_scope_generic_param_node(p)) grove_sema_define(&inner, p, true);
    }
    for (size_t i = 0; i < fn->children.len; ++i) {
        GroveAst *p = fn->children.items[i];
        if (!grove_sema_is_value_param_node(p)) continue;
        if (p->type && !grove_sema_type_exists(&inner, p->type))
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E211", p->span, "parameter type must exist", "unknown parameter type for '%.*s'", (int)p->name.len, p->name.data);
        if (p->a && p->a->kind == AST_TUPLE_PATTERN) {
            if (!p->type) grove_diag(scope->c, GROVE_DIAG_ERROR, "E331", p->span,
                                     "write `(x, y): (T1, T2)` for a destructured parameter",
                                     "destructured tuple parameter requires an explicit tuple type");
            else grove_sema_bind_tuple_pattern(&inner, p->a, p->type, false);
        } else {
            grove_sema_define(&inner, p, p->is_const_param || (grove_str_eq_c(p->name, "self") && !p->is_mut_ref));
        }
    }
    if (fn->type && !grove_sema_type_exists(&inner, fn->type))
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E212", fn->span, "return type must exist", "unknown return type for local function '%.*s'", (int)fn->name.len, fn->name.data);
    if (fn->a) grove_sema_sema_stmt(&inner, fn->a);
    grove_sema_collect_local_captures_walk(scope, fn, fn->a);
    /* Captures do not alter the user-visible function type.  They are hidden
       closure-environment fields and therefore remain ABI-private. */
    (void)ft;
    if (fn->a && !grove_sema_type_is_unit(fn->type) && !grove_sema_stmt_guarantees_return(fn->a))
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E242", fn->span, "return a value on every path or change the return type to ()", "local function '%.*s' may exit without returning a value", (int)fn->name.len, fn->name.data);
}

void grove_sema_sema_local_aggregate(Scope *scope, GroveAst *node) {
    if (!scope || !node) return;
    Scope decl = { scope->c, {0}, scope, NULL, node->name, {0}, scope->strict, scope->module, 0 };
    decl.warning_suppression = scope->warning_suppression | grove_sema_warning_mask_for_node(node);
    for (size_t i = 0; i < node->children.len; ++i) {
        GroveAst *field = node->children.items[i];
        if (field->kind == AST_FIELD && !grove_sema_type_exists(&decl, field->type))
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E208", field->span, "field type must exist in this lexical scope", "unknown type for field '%.*s'", (int)field->name.len, field->name.data);
    }

    /* Nested structs/enums use the same member declaration model as module
       aggregates. Their functions must be visible to receiver lookup and
       lowered as lexical closures, but never as plain names in the enclosing
       block. Registering the function ASTs preserves that distinction. */
    for (size_t i = 0; i < node->children.len; ++i) {
        GroveAst *member = node->children.items[i];
        if (!member || member->kind != AST_FUNCTION) continue;
        member->is_local = true;
        member->c = node;
        member->receiver_decl = node;
        grove_sema_register_local_decl(scope, member);
        grove_sema_sema_local_function(scope, member);
    }
    grove_vec_free(&decl.syms);
}

bool grove_sema_is_local_item(GroveAst *node) {
    return node && node->is_local && (node->kind == AST_FUNCTION || node->kind == AST_STRUCT || node->kind == AST_DATA || node->kind == AST_ENUM);
}

static bool grove_sema_is_ephemeral_format_args(const GroveAst *e) {
    return e && e->ephemeral_format_args;
}


static void grove_sema_when_bind_enum_payloads(Scope *scope, GroveAst *subject,
                                               GroveAst *arm) {
    if (!scope || !subject || !arm || !arm->a || arm->when_relative) return;
    if (!(arm->a->kind == AST_CALL && arm->a->a && arm->a->a->kind == AST_STATIC_ACCESS)) return;
    GroveStr ename = grove_sema_recv_name_from_static_base(arm->a->a->a);
    GroveAst *en = grove_sema_find_enum_decl(scope->c, ename);
    GroveAst *variant = grove_sema_find_enum_variant(scope->c, ename, arm->a->a->name);
    GroveType *match_ty = grove_sema_infer_expr_type(scope, subject);
    for (size_t j = 0; variant && j < arm->a->children.len && j < variant->children.len; ++j) {
        GroveAst *arg = arm->a->children.items[j];
        if (!arg || arg->kind != AST_NAME || grove_str_eq_c(arg->name, "_")) continue;
        GroveAst *payload = variant->children.items[j];
        GroveAst *bind = grove_ast(scope->c, AST_VAR, arg->span);
        bind->name = arg->name;
        bind->type = grove_sema_substitute_type(scope->c, payload->type, en, match_ty);
        grove_sema_define(scope, bind, false);
        arg->binding_decl = bind;
        arg->c = bind;
    }
}

static GroveType *grove_sema_when_arm_type(Scope *scope, GroveAst *body, GroveType *expected) {
    if (!body) return grove_sema_make_type(scope->c, TYPE_UNIT, (GroveSpan){0});
    if (body->kind == AST_BLOCK) {
        grove_sema_sema_stmt(scope, body);
        return grove_sema_block_trailing_type(scope, body, expected);
    }
    grove_sema_sema_expr(scope, body);
    return grove_sema_infer_expr_type_expected(scope, body, expected);
}

static bool grove_sema_when_is_byte_slice(GroveType *t) {
    return t && t->kind == TYPE_SLICE && t->elem && t->elem->kind == TYPE_U8;
}

static bool grove_sema_when_is_string(GroveType *t) {
    return t && (t->kind == TYPE_NAMED || t->kind == TYPE_GENERIC) &&
           grove_str_eq_c(t->name, "String");
}

static bool grove_sema_when_enum_is_exhaustive(Scope *scope, GroveAst *w,
                                                GroveType *subject_ty) {
    if (!scope || !w || !subject_ty ||
        !(subject_ty->kind == TYPE_NAMED || subject_ty->kind == TYPE_GENERIC)) return false;
    GroveAst *en = grove_sema_find_enum_decl(scope->c, subject_ty->name);
    if (!en) return false;
    for (size_t vi = 0; vi < en->children.len; ++vi) {
        GroveAst *variant = en->children.items[vi];
        if (!variant || variant->kind != AST_VARIANT) continue;
        bool found = false;
        for (size_t ai = 0; ai < w->children.len; ++ai) {
            GroveAst *arm = w->children.items[ai];
            if (!arm || !arm->a) continue;
            if (arm->a->kind == AST_PATTERN_WILDCARD) return true;
            GroveAst *selected = grove_sema_find_enum_variant(scope->c,
                arm->a->kind == AST_CALL && arm->a->a && arm->a->a->kind == AST_STATIC_ACCESS
                    ? grove_sema_recv_name_from_static_base(arm->a->a->a) : (GroveStr){0},
                arm->a->kind == AST_CALL && arm->a->a && arm->a->a->kind == AST_STATIC_ACCESS
                    ? arm->a->a->name : (GroveStr){0});
            if (selected == variant) { found = true; break; }
        }
        if (!found) return false;
    }
    return true;
}

static void grove_sema_sema_when(Scope *scope, GroveAst *w) {
    if (!scope || !w) return;
    GroveType *subject_ty = NULL;
    if (w->when_has_subject) {
        grove_sema_sema_expr(scope, w->a);
        subject_ty = grove_sema_infer_expr_type(scope, w->a);
    }
    GroveType *result_ty = NULL;
    bool has_else = false;
    for (size_t i = 0; i < w->children.len; ++i) {
        GroveAst *arm = w->children.items[i];
        if (!arm) continue;
        Scope arm_scope = { scope->c, {0}, scope, scope->return_type, scope->function_name,
                            scope->receiver_name, scope->strict, scope->module, 0 };
        arm_scope.warning_suppression = scope->warning_suppression |
                                        grove_sema_warning_mask_for_node(arm);
        bool wildcard = arm->a && arm->a->kind == AST_PATTERN_WILDCARD;
        has_else |= wildcard;
        if (w->when_has_subject) {
            if (arm->when_relative) {
                GroveAst test = *arm->a;
                test.a = w->a;
                grove_sema_sema_expr(&arm_scope, &test);
                GroveType *test_ty = grove_sema_infer_expr_type(&arm_scope, &test);
                if (!test_ty || test_ty->kind != TYPE_BOOL)
                    grove_diag(scope->c, GROVE_DIAG_ERROR, "E281", arm->a->span,
                               "a relative when arm must compare the subject and produce Bool",
                               "invalid relative when condition");
                arm->match_eq_target = test.c;
                arm->a->c = test.c;
            } else if (!wildcard) {
                grove_sema_when_bind_enum_payloads(&arm_scope, w->a, arm);
                bool enum_arm = arm->a && arm->a->kind == AST_CALL && arm->a->a &&
                                arm->a->a->kind == AST_STATIC_ACCESS &&
                                grove_sema_find_enum_variant(scope->c,
                                    grove_sema_recv_name_from_static_base(arm->a->a->a), arm->a->a->name);
                if (arm->a && arm->a->kind == AST_RANGE) {
                    if (!subject_ty || !grove_sema_type_is_numeric_semantic(scope, subject_ty))
                        grove_diag(scope->c, GROVE_DIAG_ERROR, "E265", arm->a->span,
                                   "range when arms require a numeric subject", "range pattern used with non-numeric when subject");
                    grove_sema_sema_expr(&arm_scope, arm->a);
                } else if (!enum_arm) {
                    GroveAst eq = {0};
                    eq.kind = AST_BINARY; eq.span = arm->a ? arm->a->span : w->span;
                    eq.name = (GroveStr){ (char *)"==", 2 }; eq.a = w->a; eq.b = arm->a;
                    grove_sema_sema_expr(&arm_scope, &eq);
                    arm->match_eq_target = eq.c;
                } else {
                    grove_sema_sema_expr(&arm_scope, arm->a);
                }
            }
        } else if (!wildcard) {
            grove_sema_sema_expr(&arm_scope, arm->a);
            GroveType *condition = grove_sema_infer_expr_type(&arm_scope, arm->a);
            if (!condition || condition->kind != TYPE_BOOL)
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E281", arm->a ? arm->a->span : w->span,
                           "when without a subject requires Bool conditions", "when condition is not Bool");
        }
        GroveType *arm_ty = grove_sema_when_arm_type(&arm_scope, arm->b, result_ty);
        if (!result_ty) result_ty = arm_ty;
        else if (arm_ty && !grove_sema_types_compatible(arm_ty, arm->b, result_ty)) {
            /* Text literals are byte slices at their definition site.  A when
               expression that also returns an owned String has one natural
               common result: construct String for the literal arms. This is
               a type rule, not an enum/Result special case. */
            if (grove_sema_when_is_byte_slice(result_ty) && grove_sema_when_is_string(arm_ty))
                result_ty = arm_ty;
            else if (!(grove_sema_when_is_string(result_ty) && grove_sema_when_is_byte_slice(arm_ty)))
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E282", arm->span,
                           "every when expression arm must produce a compatible value",
                           "when arm type does not match previous arm type");
        }
        grove_vec_free(&arm_scope.syms);
    }
    if (w->flag && !has_else && !grove_sema_when_enum_is_exhaustive(scope, w, subject_ty)) {
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E283", w->span,
                   "when expressions need else unless all enum variants are covered",
                   "non-exhaustive when expression");
    }
    w->type = result_ty ? result_ty : grove_sema_make_type(scope->c, TYPE_UNIT, w->span);
}


/* Bind every name introduced by a match pattern, including nested enum
   constructors such as Result:Ok(Option:Some(value)).  The old match pass
   only looked one payload level deep, so a later resolve-all pass lost the
   type of `value`; downstream overload resolution then saw an untyped name.
   This walks the pattern and substitutes each variant payload against the
   concrete subject/payload type at that level. */
static void grove_sema_bind_match_pattern(Scope *scope, GroveAst *pattern, GroveType *expected) {
    if (!scope || !pattern || !expected) return;
    if (pattern->kind == AST_PATTERN_WILDCARD) return;
    if (pattern->kind == AST_NAME) {
        GroveAst *bind = grove_ast(scope->c, AST_VAR, pattern->span);
        bind->name = pattern->name;
        bind->type = expected;
        grove_sema_define(scope, bind, false);
        return;
    }
    if (pattern->kind == AST_TUPLE_PATTERN) {
        if (expected->kind != TYPE_TUPLE) return;
        for (size_t i = 0; i < pattern->children.len && i < expected->args.len; ++i)
            grove_sema_bind_match_pattern(scope, pattern->children.items[i], expected->args.items[i]);
        return;
    }
    if (pattern->kind != AST_CALL || !pattern->a || pattern->a->kind != AST_STATIC_ACCESS)
        return;

    GroveAst *base = pattern->a->a;
    GroveStr enum_name = grove_sema_recv_name_from_static_base(base);
    GroveAst *enum_decl = grove_sema_find_enum_decl(scope->c, enum_name);
    GroveAst *variant = grove_sema_find_enum_variant(scope->c, enum_name, pattern->a->name);
    if (!enum_decl || !variant) return;

    for (size_t i = 0; i < pattern->children.len && i < variant->children.len; ++i) {
        GroveAst *payload = variant->children.items[i];
        if (!payload || payload->kind != AST_PARAM || !payload->type) continue;
        GroveType *payload_type = grove_sema_substitute_type(scope->c, payload->type, enum_decl, expected);
        grove_sema_bind_match_pattern(scope, pattern->children.items[i], payload_type ? payload_type : payload->type);
    }
}

void grove_sema_sema_stmt(Scope *scope, GroveAst *s) {
    if (!scope || !s) return;
    grove_sema_validate_decl_annotations(scope->c, s);
    uint32_t inherited_warning_suppression = scope->warning_suppression;
    scope->warning_suppression |= grove_sema_warning_mask_for_node(s);
    switch (s->kind) {
        case AST_VAR: {
            /* Parser scopes do not retain a parent pointer. Record this once
               during semantic entry so constant folding, diagnostics and later
               backend passes agree on whether a binding is function-local. */
            if (scope->function_name.len) s->is_local = true;
            if (s->b && s->b->kind == AST_TUPLE_PATTERN) {
                if (s->type && !grove_sema_type_exists(scope, s->type))
                    grove_diag(scope->c, GROVE_DIAG_ERROR, "E206", s->span,
                               "check the destructuring type", "unknown type in tuple binding");
                if (s->type && s->a && s->a->kind == AST_UNIT_FN)
                    grove_sema_infer_expr_type_expected(scope, s->a, s->type);
                grove_sema_sema_expr(scope, s->a);
                GroveType *value_ty = s->a
                    ? grove_sema_infer_expr_type_expected(scope, s->a, s->type) : NULL;
                if (s->type && value_ty && !grove_sema_types_compatible(value_ty, s->a, s->type)) {
                    grove_diag(scope->c, GROVE_DIAG_ERROR, "E236", s->span,
                               "make the initializer match the annotated tuple type",
                               "tuple destructuring initializer has an incompatible type");
                }
                if (!s->type) s->type = value_ty;
                /* With an annotation, field bindings inherit the declared tuple
                   fields; without one they inherit the initializer's inferred
                   structural type. */
                GroveType *pattern_ty = s->type ? s->type : value_ty;
                if (!grove_sema_bind_tuple_pattern(scope, s->b, pattern_ty, s->flag)) {
                    /* The pattern helper emits the arity/non-tuple/duplicate diagnostic. */
                }
                break;
            }
            if (grove_sema_is_ephemeral_format_args(s->a)) {
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E269", s->a->span,
                           "pass fmt.format_args(...) directly to a formatting sink", "fmt.FormatArgs is an ephemeral formatting value and cannot escape this statement");
            }
            if (s->type && !grove_sema_type_exists(scope, s->type)) grove_diag(scope->c, GROVE_DIAG_ERROR, "E206", s->span, "check the variable type", "unknown type for binding '%.*s'", (int)s->name.len, s->name.data);
            if (s->type && s->a && s->a->kind == AST_UNIT_FN) grove_sema_infer_expr_type_expected(scope, s->a, s->type);
            grove_sema_sema_expr(scope, s->a);
            /* Preserve receiver provenance for aliases created from self or
               from another receiver-derived local. Visibility uses this only
               for private field access inside the current method. */
            s->is_receiver_derived = grove_sema_access_is_method_self(scope, s->a);
            if (!s->type && s->a) s->type = grove_sema_infer_expr_type(scope, s->a);
            if (s->type && s->a) grove_sema_sema_enum_constructor_expected(scope, s->a, s->type);
            if (!s->type && s->a && s->a->kind == AST_CALL && grove_sema_infer_expr_type_expected(scope, s->a, NULL)) {
                GroveType *it = grove_sema_infer_expr_type_expected(scope, s->a, NULL);
                GroveAst *en = (it && (it->kind == TYPE_NAMED || it->kind == TYPE_GENERIC)) ? grove_sema_find_enum_decl(scope->c, it->name) : NULL;
                if (en && grove_sema_generic_param_count(en) && it->args.len != grove_sema_generic_param_count(en))
                    grove_diag(scope->c, GROVE_DIAG_ERROR, "E257", s->span, "add an explicit variable type or explicit enum generic arguments", "cannot infer generic enum type for '%.*s'", (int)s->name.len, s->name.data);
            }
            if (s->type && s->a && !grove_sema_types_compatible(grove_sema_infer_expr_type_expected(scope, s->a, s->type), s->a, s->type)) {
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E236", s->span, "change the declared type or cast the initializer", "initializer for '%.*s' has incompatible type", (int)s->name.len, s->name.data);
            }
            grove_sema_define(scope, s, s->flag);
            break;
        }
        case AST_DELETE: {
            GroveStr name = s->a ? s->a->name : (GroveStr){0};
            bool removed = grove_sema_delete_current(scope, name);
            if (!removed && !s->is_capture) grove_diag(scope->c, GROVE_DIAG_ERROR, "E280", s->span,
                "delete only names declared in this lexical scope", "cannot delete unknown local name '%.*s'", (int)name.len, name.data);
            break;
        }
        case AST_DEFER:
            if (s->a && s->a->kind == AST_BLOCK) grove_sema_sema_stmt(scope, s->a);
            else grove_sema_sema_expr(scope, s->a);
            break;
        case AST_RETURN: {
            if (grove_sema_is_ephemeral_format_args(s->a)) {
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E269", s->a->span,
                           "pass fmt.format_args(...) directly to a formatting sink", "fmt.FormatArgs is an ephemeral formatting value and cannot escape this statement");
            }
            grove_sema_sema_expr(scope, s->a);
            GroveType *ret = scope->return_type;
            if (grove_sema_type_is_unit(ret) && s->a) {
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E237", s->span, "use 'return;' or change the function return type", "cannot return a value from a void function");
            } else if (!grove_sema_type_is_unit(ret) && !s->a) {
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E238", s->span, "return a value matching the function return type", "missing return value");
            } else if (!grove_sema_type_is_unit(ret) && s->a) {
                grove_sema_sema_enum_constructor_expected(scope, s->a, ret);
                if (!grove_sema_types_compatible(grove_sema_infer_expr_type_expected(scope, s->a, ret), s->a, ret))
                    grove_diag(scope->c, GROVE_DIAG_ERROR, "E239", s->span, "return a compatible value or cast explicitly", "return value has incompatible type");
            }
            break;
        }
        case AST_ASSIGN: {
            if (grove_sema_is_ephemeral_format_args(s->b)) {
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E269", s->b->span,
                           "pass fmt.format_args(...) directly to a formatting sink", "fmt.FormatArgs is an ephemeral formatting value and cannot escape this statement");
            }
            GroveStr imm_name = {0};
            if (grove_sema_lvalue_roots_in_immutable_binding(scope, s->a, &imm_name)) {
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E207", s->a ? s->a->span : s->span,
                          "use var for mutable bindings; const makes the entire value immutable",
                          "cannot assign through immutable binding '%.*s'", (int)imm_name.len, imm_name.data);
            }
            grove_sema_sema_expr(scope, s->a); grove_sema_sema_expr(scope, s->b);
            /* Keep alias provenance in source order. A direct local assignment
               replaces its origin; field/index writes do not replace the local
               value itself. */
            if (s->a && s->a->kind == AST_NAME) {
                GroveAst *binding = s->a->binding_decl ? s->a->binding_decl : s->a->c;
                if (binding && binding->kind == AST_VAR)
                    binding->is_receiver_derived = grove_sema_access_is_method_self(scope, s->b);
            }
            if (s->a && s->b) grove_sema_sema_enum_constructor_expected(scope, s->b, grove_sema_infer_expr_type(scope, s->a));
            if (s->a && s->b && !grove_sema_types_compatible(grove_sema_infer_expr_type_expected(scope, s->b, grove_sema_infer_expr_type(scope, s->a)), s->b, grove_sema_infer_expr_type(scope, s->a))) {
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E240", s->span, "assign a compatible value or cast explicitly", "assignment type mismatch");
            }
            break;
        }
        case AST_BLOCK: {
            Scope inner = { scope->c, {0}, scope, scope->return_type, scope->function_name, scope->receiver_name, scope->strict, scope->module, 0 };
            inner.warning_suppression = scope->warning_suppression;
            /* Hoist lexical declarations inside their block only.  This gives
               forward references and mutual recursion without leaking names
               past the closing brace. */
            for (size_t i = 0; i < s->children.len; ++i) {
                GroveAst *item = s->children.items[i];
                if (!grove_sema_is_local_item(item)) continue;
                grove_sema_register_local_decl(&inner, item);
                if (item->kind == AST_FUNCTION) {
                    grove_sema_resolve_local_method_receiver(&inner, item);
                    grove_sema_local_function_value_type(&inner, item);
                    if (!item->extra.data) grove_sema_define(&inner, item, true);
                } else {
                    grove_sema_define(&inner, item, true);
                }
            }
            for (size_t i = 0; i < s->children.len; ++i) {
                GroveAst *item = s->children.items[i];
                if (!grove_sema_is_local_item(item)) { grove_sema_sema_stmt(&inner, item); continue; }
                if (item->kind == AST_FUNCTION) grove_sema_sema_local_function(&inner, item);
                else grove_sema_sema_local_aggregate(&inner, item);
            }
            break;
        }
        case AST_IF:
            grove_sema_sema_expr(scope, s->a); grove_sema_sema_stmt(scope, s->b); grove_sema_sema_stmt(scope, s->c); break;
        case AST_COMPTIME_IF:
            grove_sema_sema_comptime_if(scope, s, false); break;
        case AST_FOR: {
            grove_sema_sema_expr(scope, s->a);
            Scope inner = { scope->c, {0}, scope, scope->return_type, scope->function_name, scope->receiver_name, scope->strict, scope->module, 0 };
            inner.warning_suppression = scope->warning_suppression;
            GroveAst *bind = grove_ast(scope->c, AST_VAR, s->span);
            bind->name = s->name;
            if (s->a && s->a->kind == AST_RANGE) {
                GroveType *start_ty = grove_sema_infer_expr_type(scope, s->a->a);
                GroveType *end_ty = s->a->b ? grove_sema_infer_expr_type(scope, s->a->b) : NULL;
                bind->type = end_ty ? end_ty : start_ty;
            } else {
                bind->type = grove_sema_infer_expr_type(scope, s->a);
            }
            if (!bind->type) bind->type = grove_sema_make_type(scope->c, TYPE_I32, s->span);
            grove_sema_define(&inner, bind, false);
            grove_sema_sema_stmt(&inner, s->b);
            break;
        }
        case AST_WHEN:
            grove_sema_sema_when(scope, s);
            break;
        case AST_MATCH:
            grove_sema_sema_expr(scope, s->a);
            grove_sema_check_match_exhaustive(scope, s);
            for (size_t i = 0; i < s->children.len; ++i) {
                GroveAst *arm = s->children.items[i];
                Scope arm_scope = { scope->c, {0}, scope, scope->return_type, scope->function_name, scope->receiver_name, scope->strict, scope->module, 0 };
                arm_scope.warning_suppression = scope->warning_suppression |
                                                grove_sema_warning_mask_for_node(arm);
                GroveType *match_ty = grove_sema_infer_expr_type(scope, s->a);
                grove_sema_bind_match_pattern(&arm_scope, arm->a, match_ty);
                grove_sema_sema_expr(&arm_scope, arm->a);
                bool wildcard_arm = arm->a && arm->a->kind == AST_PATTERN_WILDCARD;
                bool enum_arm = false;
                if (arm->a && arm->a->kind == AST_CALL && arm->a->a && arm->a->a->kind == AST_STATIC_ACCESS) {
                    GroveStr ename = grove_sema_recv_name_from_static_base(arm->a->a->a);
                    enum_arm = grove_sema_find_enum_variant(scope->c, ename, arm->a->a->name) != NULL;
                }
                if (arm->a && arm->a->kind == AST_RANGE) {
                    if (!match_ty || !grove_sema_type_is_numeric_semantic(scope, match_ty)) {
                        grove_diag(scope->c, GROVE_DIAG_ERROR, "E265", arm->a->span,
                                  "range match arms require a numeric match value",
                                  "range pattern used with non-numeric match value");
                    } else {
                        GroveType *lo_ty = grove_sema_infer_expr_type(scope, arm->a->a);
                        GroveType *hi_ty = arm->a->b ? grove_sema_infer_expr_type(scope, arm->a->b) : NULL;
                        if ((lo_ty && !grove_sema_type_is_numeric_semantic(scope, lo_ty)) || (hi_ty && !grove_sema_type_is_numeric_semantic(scope, hi_ty))) {
                            grove_diag(scope->c, GROVE_DIAG_ERROR, "E266", arm->a->span,
                                      "range pattern bounds must be numeric",
                                      "range pattern has non-numeric bound");
                        }
                    }
                } else if (arm->a && !wildcard_arm && !enum_arm) {
                    GroveAst eq = {0};
                    GroveStr eq_name = { (char *)"==", 2 };
                    eq.kind = AST_BINARY;
                    eq.span = arm->a->span;
                    eq.name = eq_name;
                    eq.a = s->a;
                    eq.b = arm->a;
                    grove_sema_sema_expr(&arm_scope, &eq);
                    /* Keep the resolved declaration on the arm.  The backend
                       creates a temporary comparison AST while lowering a
                       match, and that temporary must not redo overload grove_sema_lookup
                       or lose user-defined operators. */
                    arm->match_eq_target = eq.c;
                }
                if (arm->b && arm->b->kind == AST_BLOCK) grove_sema_sema_stmt(&arm_scope, arm->b);
                else grove_sema_sema_expr(&arm_scope, arm->b);
            }
            break;
        case AST_BREAK:
        case AST_CONTINUE:
            /* Backend validates that a dynamic loop target is active. Keeping
               these as statements here avoids treating the keywords as names. */
            break;
        case AST_EXPR_STMT:
            if (grove_sema_is_ephemeral_format_args(s->a)) {
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E269", s->a->span,
                           "pass fmt.format_args(...) directly to a formatting sink", "fmt.FormatArgs is an ephemeral formatting value and cannot escape this statement");
            }
            grove_sema_sema_expr(scope, s->a); break;
        default:
            grove_sema_sema_expr(scope, s); break;
    }
    scope->warning_suppression = inherited_warning_suppression;
}
