#include "sema_internal.h"

/* Trait implementation methods are ordinary static Grove functions nested in
   a declaration registry, not ordinary module symbols.  They still need the
   full function semantic pass: parameter/type validation, body resolution,
   return-flow checking and generic scope.  Keeping this path explicit avoids
   the historical bug where an implementation could be selected at a call
   site while its body had never been semantically materialized. */
static void grove_sema_check_trait_impl_methods(Scope *top, GroveAst *impl, GroveAst *root) {
    if (!top || !impl || impl->kind != AST_TRAIT_IMPL) return;

    Scope impl_scope = { top->c, {0}, top, NULL, impl->name, {0}, top->strict, root, 0 };
    impl_scope.warning_suppression = top->warning_suppression |
                                     grove_sema_warning_mask_for_node(impl);
    for (size_t i = 0; i < impl->children.len; ++i) {
        GroveAst *node = impl->children.items[i];
        if (grove_sema_is_scope_generic_param_node(node)) grove_sema_define(&impl_scope, node, true);
    }

    for (size_t i = 0; i < impl->children.len; ++i) {
        GroveAst *method = impl->children.items[i];
        if (!method || method->kind != AST_FUNCTION) continue;

        Scope fn = { top->c, {0}, &impl_scope, method->type, method->name,
                     method->extra, top->strict, root, 0 };
        fn.warning_suppression = impl_scope.warning_suppression |
                                 grove_sema_warning_mask_for_node(method);
        grove_sema_ensure_implicit_method_param_types(&fn, method);

        for (size_t j = 0; j < method->children.len; ++j) {
            GroveAst *param = method->children.items[j];
            if (grove_sema_is_scope_generic_param_node(param)) grove_sema_define(&fn, param, true);
        }
        for (size_t j = 0; j < method->children.len; ++j) {
            GroveAst *param = method->children.items[j];
            if (param->kind != AST_PARAM || grove_sema_is_scope_generic_param_node(param) ||
                grove_str_eq_c(param->name, "...")) continue;
            if (param->type && !grove_sema_type_exists(&fn, param->type)) {
                grove_diag(top->c, GROVE_DIAG_ERROR, "E211", param->span,
                           "parameter type must exist", "unknown parameter type for '%.*s'",
                           (int)param->name.len, param->name.data);
            }
            if (param->a && param->a->kind == AST_TUPLE_PATTERN) {
                if (!param->type) grove_diag(top->c, GROVE_DIAG_ERROR, "E331", param->span,
                                              "write `(x, y): (T1, T2)` for a destructured parameter",
                                              "destructured tuple parameter requires an explicit tuple type");
                else grove_sema_bind_tuple_pattern(&fn, param->a, param->type, false);
            } else {
                grove_sema_define(&fn, param, param->is_const_param);
            }
        }
        if (method->type && !grove_sema_type_exists(&fn, method->type)) {
            grove_diag(top->c, GROVE_DIAG_ERROR, "E212", method->span,
                       "return type must exist", "unknown return type for function '%.*s'",
                       (int)method->name.len, method->name.data);
        }
        GroveStr intr = {0};
        bool intrinsic = grove_sema_attr_is_intrinsic(method, &intr);
        if (intrinsic && !grove_sema_valid_intrinsic(intr)) {
            grove_diag(top->c, GROVE_DIAG_ERROR, "E209", method->span,
                       "use a registered compiler intrinsic name", "unknown intrinsic '%.*s'",
                       (int)intr.len, intr.data);
        }
        if (intrinsic && method->a) {
            grove_diag(top->c, GROVE_DIAG_ERROR, "E210", method->span,
                       "remove the body after the intrinsic declaration", "intrinsic function must be declared without a body");
        }
        if (!method->a && !intrinsic) {
            grove_diag(top->c, GROVE_DIAG_ERROR, "E277", method->span,
                       "provide an ordinary Grove body for every implemented method",
                       "trait implementation method '%.*s' requires a body",
                       (int)method->name.len, method->name.data);
        } else if (method->a && top->strict) {
            grove_sema_sema_stmt(&fn, method->a);
            if (!grove_sema_type_is_unit(method->type) && !grove_sema_stmt_guarantees_return(method->a)) {
                grove_diag(top->c, GROVE_DIAG_ERROR, "E238", method->span,
                           "return a value on every control-flow path",
                           "missing return in trait implementation method '%.*s'",
                           (int)method->name.len, method->name.data);
            }
        }
        grove_vec_free(&fn.syms);
    }
    grove_vec_free(&impl_scope.syms);
}

bool grove_sema_module(GroveCompiler *c, GroveAst *root) {
    bool root_module = c && c->modules.len && root == c->modules.items[0];
    /* Regular semantic validation diagnoses the root program.  The later
       imported-body binding pass sets `resolve_all_function_bodies` so every
       executable library body receives the same semantic call targets without
       changing the compiler's user-facing diagnostic policy for dependencies. */
    Scope top = { c, {0}, NULL, NULL, {0}, {0}, c->resolve_all_function_bodies || root_module, root, 0 };
    /* Trait-target normalization mutates implementation ASTs. All modules are
       loaded before sema starts, so doing it once per session avoids duplicate
       synthetic target parameters and removes an O(modules^2) scan from every
       module pass. */
    if (!c->trait_impl_targets_prepared) {
        grove_sema_prepare_trait_impl_targets(&top);
        c->trait_impl_targets_prepared = true;
    }
    if (!root->flag) grove_sema_seed_core_prelude(&top);
    for (size_t i = 0; i < root->children.len; ++i) {
        GroveAst *n = root->children.items[i];
        if (n->is_local) continue;
        if (n->kind == AST_USE) grove_sema_define_use_import(&top, n);
        if (n->kind == AST_STRUCT || n->kind == AST_DATA || n->kind == AST_ENUM || n->kind == AST_TYPE_SIGNATURE || n->kind == AST_TRAIT ||
            (n->kind == AST_FUNCTION && !grove_sema_function_is_macro(n) &&
             !grove_sema_function_is_inherent_member(n) &&
             !(n->c && n->c->kind == AST_TRAIT_IMPL)) || n->kind == AST_VAR)
            grove_sema_define(&top, n, true);
    }
    for (size_t i = 0; i < root->children.len; ++i) {
        GroveAst *n = root->children.items[i];
        if (n->is_local) continue;
        grove_sema_validate_decl_annotations(c, n);
        if (n->kind == AST_VAR) {
            if (!n->is_const) {
                grove_diag(c, GROVE_DIAG_ERROR, "E243", n->span, "top-level mutable state is not part of Grove 1.0; use const", "top-level binding '%.*s' must be const", (int)n->name.len, n->name.data);
            }
            if (n->type && !grove_sema_type_exists(&top, n->type)) {
                grove_diag(c, GROVE_DIAG_ERROR, "E244", n->span, "constant type must exist", "unknown type for const '%.*s'", (int)n->name.len, n->name.data);
            }
            if (n->a) {
                grove_sema_sema_expr(&top, n->a);
                if (n->type && !grove_sema_types_compatible(grove_sema_infer_expr_type_expected(&top, n->a, n->type), n->a, n->type)) {
                    grove_diag(c, GROVE_DIAG_ERROR, "E245", n->span, "initialize the constant with a compatible value", "const initializer type mismatch");
                }
            }
            continue;
        }
        if (n->kind == AST_STRUCT || n->kind == AST_DATA || n->kind == AST_ENUM || n->kind == AST_TYPE_SIGNATURE || n->kind == AST_TRAIT || n->kind == AST_TRAIT_IMPL) {
            Scope decl_scope = { c, {0}, &top, NULL, n->name, {0}, top.strict, root, 0 };
            decl_scope.warning_suppression = top.warning_suppression |
                                              grove_sema_warning_mask_for_node(n);
            for (size_t j = 0; j < n->children.len; ++j) {
                GroveAst *ch = n->children.items[j];
                if (grove_sema_is_scope_generic_param_node(ch)) grove_sema_define(&decl_scope, ch, true);
            }
            for (size_t j = 0; j < n->children.len; ++j) {
                GroveAst *ch = n->children.items[j];
                if (ch->kind == AST_FIELD && !grove_sema_type_exists(&decl_scope, ch->type))
                    grove_diag(c, GROVE_DIAG_ERROR, "E208", ch->span, "field type must be declared", "unknown type for field '%.*s'", (int)ch->name.len, ch->name.data);
                if (ch->kind == AST_VARIANT) {
                    grove_sema_validate_decl_annotations(c, ch);
                    for (size_t k = 0; k < ch->children.len; ++k) {
                        GroveAst *p = ch->children.items[k];
                        if (p->kind == AST_PARAM && !grove_sema_type_exists(&decl_scope, p->type))
                            grove_diag(c, GROVE_DIAG_ERROR, "E256", p->span, "variant payload type must be declared", "unknown type in variant '%.*s'", (int)ch->name.len, ch->name.data);
                    }
                }
            }
        }
        if (n->kind == AST_TRAIT_IMPL) grove_sema_check_trait_impl_methods(&top, n, root);
        if (n->kind == AST_FUNCTION && !grove_sema_function_is_macro(n)) {
            GroveStr intr = {0};
            bool intrinsic = grove_sema_attr_is_intrinsic(n, &intr);
            if (n->is_export && n->is_extern) grove_diag(c, GROVE_DIAG_ERROR, "E247", n->span, "choose either export or extern for this declaration", "function cannot be both export and extern");
            if (n->is_inline && (n->is_extern || n->is_export || n->is_variadic || !n->a)) {
                grove_diag(c, GROVE_DIAG_ERROR, "E281", n->span,
                           "inline functions need an ordinary non-exported Grove body and cannot be variadic",
                           "inline function '%.*s' is not eligible for compile-time inlining",
                           (int)n->name.len, n->name.data);
            }
            if (n->is_extern && n->a) grove_diag(c, GROVE_DIAG_ERROR, "E248", n->span, "extern functions are declarations and end with semicolon", "extern function must not have a body");
            if (n->is_export && !n->a) grove_diag(c, GROVE_DIAG_ERROR, "E249", n->span, "exported functions need a Grove body to export", "export function requires a body");
            if (n->abi.data && !(grove_str_eq_c(n->abi, "C") || grove_str_eq_c(n->abi, "Grove"))) grove_diag(c, GROVE_DIAG_ERROR, "E250", n->span, "valid ABI strings are \"C\" and \"Grove\"", "unknown ABI \"%.*s\"", (int)n->abi.len, n->abi.data);
            if (grove_sema_is_operator_method_name(n->name) && !n->extra.data) {
                grove_diag(c, GROVE_DIAG_ERROR, "E266", n->span,
                          "operator declarations must be instance methods such as Type.+(self, rhs) or a trait implementation",
                          "operator function requires a receiver type");
            }
            if (n->is_variadic && !(n->is_extern && n->abi.data && grove_str_eq_c(n->abi, "C"))) grove_diag(c, GROVE_DIAG_ERROR, "E251", n->span, "variadic declarations currently target the C ABI", "only extern \"C\" fun declarations may use ...");
            if (intrinsic) {
                if (!grove_sema_valid_intrinsic(intr)) grove_diag(c, GROVE_DIAG_ERROR, "E209", n->span, "allowed names are grove.syscall0..6, grove.mem.*, and registered core structural intrinsics", "unknown intrinsic '%.*s'", (int)intr.len, intr.data);
                if (n->a) grove_diag(c, GROVE_DIAG_ERROR, "E210", n->span, "remove the body after the intrinsic declaration", "intrinsic function must be declared without a body");
            }
            Scope fn = { c, {0}, &top, n->type, n->name, n->extra, top.strict, root, 0 };
            fn.warning_suppression = top.warning_suppression | grove_sema_warning_mask_for_node(n);
            grove_sema_ensure_implicit_method_param_types(&fn, n);
            for (size_t j = 0; j < n->children.len; ++j) {
                GroveAst *ch = n->children.items[j];
                if (grove_sema_is_scope_generic_param_node(ch)) grove_sema_define(&fn, ch, true);
            }
            for (size_t j = 0; j < n->children.len; ++j) {
                GroveAst *ch = n->children.items[j];
                if (ch->kind != AST_PARAM || grove_sema_is_scope_generic_param_node(ch) || grove_str_eq_c(ch->name, "...")) continue;
                if (ch->type && !grove_sema_type_exists(&fn, ch->type)) grove_diag(c, GROVE_DIAG_ERROR, "E211", ch->span, "parameter type must exist", "unknown parameter type for '%.*s'", (int)ch->name.len, ch->name.data);
                if (ch->a && ch->a->kind == AST_TUPLE_PATTERN) {
                    if (!ch->type) grove_diag(c, GROVE_DIAG_ERROR, "E331", ch->span,
                                                "write `(x, y): (T1, T2)` for a destructured parameter",
                                                "destructured tuple parameter requires an explicit tuple type");
                    else grove_sema_bind_tuple_pattern(&fn, ch->a, ch->type, false);
                } else {
                    grove_sema_define(&fn, ch, ch->is_const_param || (grove_str_eq_c(ch->name, "self") && !ch->is_mut_ref));
                }
            }
            if (n->type && !grove_sema_type_exists(&fn, n->type)) grove_diag(c, GROVE_DIAG_ERROR, "E212", n->span, "return type must exist", "unknown return type for function '%.*s'", (int)n->name.len, n->name.data);
            if (!n->extra.data && grove_str_eq_c(n->name, "main") && n->type && !(n->type->kind == TYPE_UNIT || n->type->kind == TYPE_I32)) {
                grove_diag(c, GROVE_DIAG_ERROR, "E241", n->span, "main must return () or I32", "invalid main return type");
            }
            for (size_t j = 0; j < n->children.len; ++j) {
                GroveAst *ch = n->children.items[j];
                if (ch->kind == AST_PARAM && grove_str_eq_c(ch->name, "self") && !ch->type && n->extra.data) {
                    /*
                       `self` is the receiver type, not the full method generic
                       list.  For `String.parse<T>(self)`, the receiver has zero
                       generics, so self must be `String`, not `String<T>`.
                       For `Vec<T>.map<U>(self, ...)`, self is `Vec<T>` while
                       `U` remains a method-only generic.  Count generics from
                       the receiver declaration and copy only that prefix from
                       the method declaration's generic list.
                    */
                    GroveAst *recv_decl = grove_sema_find_struct_decl(c, n->extra);
                    if (!recv_decl) recv_decl = grove_sema_find_enum_decl(c, n->extra);
                    size_t recv_gcount = recv_decl ? grove_sema_generic_param_count(recv_decl) : 0;
                    GroveTypeKind primitive_kind = TYPE_INVALID;
                    bool primitive_receiver = recv_gcount == 0 && grove_sema_primitive_kind_from_name(n->extra, &primitive_kind);
                    GroveType *self_ty = grove_type(c, primitive_receiver ? primitive_kind : (recv_gcount ? TYPE_GENERIC : TYPE_NAMED), ch->span);
                    self_ty->name = n->extra;
                    for (size_t gi = 0; gi < recv_gcount; ++gi) {
                        GroveAst *gp = grove_sema_generic_param_at(n, gi);
                        if (!gp) break;
                        GroveType *gt = grove_type(c, TYPE_NAMED, gp->span);
                        gt->name = gp->name;
                        grove_vec_push(&self_ty->args, gt);
                    }
                    ch->type = self_ty;
                }
            }
            if (n->extra.data && grove_sema_is_operator_method_name(n->name)) {
                GroveType *rhs_ty = NULL;
                GroveAst *self_param = grove_sema_function_value_param_at(n, 0);
                if (self_param && self_param->type) rhs_ty = self_param->type;
                for (size_t j = 0; j < n->children.len; ++j) {
                    GroveAst *ch = n->children.items[j];
                    if (ch->kind == AST_PARAM && grove_str_eq_c(ch->name, "rhs") && !ch->type) ch->type = rhs_ty;
                }
            }
            bool macro_declaration = grove_sema_function_is_macro(n);
            if (macro_declaration) {
                if (!n->a) {
                    grove_diag(c, GROVE_DIAG_ERROR, "E261", n->span, "macros need at least one rule", "macro '%.*s' has no expansion rule", (int)n->name.len, n->name.data);
                }
            } else if (top.strict && n->a) {
                grove_sema_sema_stmt(&fn, n->a);
            }
            if (!macro_declaration && top.strict && !intrinsic && n->a && !grove_sema_type_is_unit(n->type) && !grove_sema_stmt_guarantees_return(n->a)) {
                grove_diag(c, GROVE_DIAG_ERROR, "E242", n->span, "return a value on every path or change the return type to ()", "function '%.*s' may exit without returning a value", (int)n->name.len, n->name.data);
            }
        }
    }
    /* All modules have been parsed before semantic analysis begins.  Validate
       trait declarations and the global implementation registry once, after
       ordinary declaration names are available. */
    if (!c->traits_validated) {
        grove_sema_validate_traits(&top);
        c->traits_validated = true;
    }
    return !c->had_error;
}

bool grove_sema_verify_resolved_calls_walk(GroveCompiler *c, GroveAst *n, GroveVec *seen) {
    if (!n) return true;
    for (size_t i = 0; i < seen->len; ++i) if (seen->items[i] == n) return true;
    grove_vec_push(seen, n);

    if (n->kind == AST_FUNCTION && grove_sema_function_is_macro(n)) return true;
    /* `if!` owns inactive source branches.  The normal semantic pass binds
       its selected branch, and the imported-body pass binds both branches
       only when selection is deferred by an uninstantiated generic.  Walking
       raw syntax here would incorrectly reject deliberately dead calls. */
    if (n->kind == AST_COMPTIME_IF) return true;
    if (n->kind == AST_CALL && !n->call_resolved) {
        GroveStr name = grove_sema_call_public_name(n);
        grove_diag(c, GROVE_DIAG_ERROR, "E272", n->span,
                  "this call must be resolved during semantic analysis before code generation",
                  "semantic call binding did not resolve '%.*s'", (int)name.len,
                  name.data ? name.data : "<call>");
        return false;
    }

    bool ok = true;
    ok &= grove_sema_verify_resolved_calls_walk(c, n->a, seen);
    ok &= grove_sema_verify_resolved_calls_walk(c, n->b, seen);
    /* `c` is an else branch only for control-flow nodes.  For calls and
       operators it is a semantic declaration reference and must not be
       followed into a cyclic function graph. */
    if (n->kind == AST_TERNARY)
        ok &= grove_sema_verify_resolved_calls_walk(c, n->c, seen);
    else if (n->kind != AST_CALL && n->kind != AST_BINARY)
        ok &= grove_sema_verify_resolved_calls_walk(c, n->c, seen);
    for (size_t i = 0; i < n->children.len; ++i)
        ok &= grove_sema_verify_resolved_calls_walk(c, n->children.items[i], seen);
    return ok;
}

bool grove_resolve_all_call_targets(GroveCompiler *c) {
    if (!c || c->had_error) return false;

    bool saved_suppress = c->suppress_diags;
    bool saved_resolve_all = c->resolve_all_function_bodies;
    c->suppress_diags = true;
    c->resolve_all_function_bodies = true;

    /* Revisit every executable body in binding-only mode.  Reprocessing the
       root is required for generic `if!` bodies: their ordinary semantic pass
       intentionally leaves type-dependent branches deferred, while this pass
       records both possible source call targets without changing diagnostics
       or branch selection. */
    for (size_t i = 0; i < c->modules.len; ++i)
        grove_sema_module(c, c->modules.items[i]);

    c->resolve_all_function_bodies = saved_resolve_all;
    c->suppress_diags = saved_suppress;
    if (c->had_error) return false;

    GroveVec seen = {0};
    bool ok = true;
    for (size_t i = 0; i < c->modules.len; ++i)
        ok &= grove_sema_verify_resolved_calls_walk(c, c->modules.items[i], &seen);
    grove_vec_free(&seen);
    return ok && !c->had_error;
}
