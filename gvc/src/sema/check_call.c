#include "sema_internal.h"

/* Macro declarations are removed before semantic analysis. Lambda captures
   have their own AST_PARAM.is_capture marker, so macro classification is
   based only on AST_MACRO declarations. */
bool grove_sema_function_is_macro(GroveAst *fn) {
    return fn && fn->kind == AST_MACRO;
}

bool grove_sema_function_is_inherent_member(const GroveAst *fn) {
    if (!fn || fn->kind != AST_FUNCTION) return false;
    if (fn->receiver_decl &&
        (fn->receiver_decl->kind == AST_STRUCT || fn->receiver_decl->kind == AST_DATA ||
         fn->receiver_decl->kind == AST_ENUM))
        return true;
    return fn->c &&
           (fn->c->kind == AST_STRUCT || fn->c->kind == AST_DATA ||
            fn->c->kind == AST_ENUM);
}

GroveStr grove_sema_recv_name_from_static_base(GroveAst *base) {
    GroveStr z = {0};
    if (!base) return z;
    if (base->kind == AST_NAME) return base->name;
    if (base->kind == AST_FIELD_ACCESS || base->kind == AST_STATIC_ACCESS) return base->name;
    return z;
}

GroveStr grove_sema_call_public_name(GroveAst *call) {
    GroveStr z = {0};
    if (!call || call->kind != AST_CALL || !call->a) return z;
    GroveAst *callee = call->a;
    if (callee->kind == AST_NAME) return callee->name;
    if (callee->kind == AST_FIELD_ACCESS || callee->kind == AST_STATIC_ACCESS) return callee->name;
    return z;
}

/* Generic arguments must be resolved from the argument expression before an
   unresolved parameter type is used as an expected result. Feeding a free
   type variable into a nested call would make that nested call try to return
   the caller's unbound type variable rather than its own concrete result.
   Lambda expressions are the exception: they require the function-shaped
   expectation to infer parameter types, so they retain it and are unified
   afterwards. */
static GroveType *grove_sema_infer_generic_argument(Scope *scope, GroveAst *arg,
                                                     GroveType *expected, InferCtx *ic) {
    if (expected && ic && grove_sema_type_contains_unbound_generic(ic, expected) &&
        (!arg || arg->kind != AST_UNIT_FN)) {
        return grove_sema_infer_expr_type_expected(scope, arg, NULL);
    }
    return grove_sema_infer_expr_type_expected(scope, arg, expected);
}

int grove_sema_arg_score(GroveType *arg, GroveAst *arg_expr, GroveType *param) {
    if (!param) return 1000;
    if (!arg) return 1000;
    if (grove_sema_type_same(arg, param)) return 0;
    /* String literals already have []U8 type.  Pointer adaptation exists for
       C-facing APIs, independently of any Grove String container. */
    if (arg_expr && arg_expr->kind == AST_STRING && grove_sema_type_is_pointer_u8(param)) return 1;
    if (arg->kind == TYPE_ARRAY && param->kind == TYPE_SLICE &&
        grove_sema_type_same(arg->elem, param->elem)) return 1;
    if (grove_sema_type_is_numeric(arg) && grove_sema_type_is_numeric(param)) return 4;
    return 1000;
}

CallInfo grove_sema_analyze_call(Scope *scope, GroveAst *call) {
    CallInfo info = {0};
    info.name = grove_sema_call_public_name(call);
    GroveAst *callee = call ? call->a : NULL;
    if (!callee) return info;
    if (callee->kind == AST_STATIC_ACCESS) {
        /* `:` is a single path separator for both associated items and module
           namespaces.  Namespace recognition comes from ordinary `use`
           bindings, not a spellings table, so any imported module gains the
           same behavior. */
        if (callee->a && callee->a->kind == AST_NAME) {
            Sym *sym = grove_sema_lookup_static_base(scope, callee->a->name);
            if (sym && grove_sema_is_namespace_alias(sym->node)) {
                info.namespace_call = true;
                info.namespace_path = sym->node->extra;
                return info;
            }
            if (sym && sym->node && (sym->node->kind == AST_STRUCT || sym->node->kind == AST_DATA || sym->node->kind == AST_ENUM)) {
                /* `Vec<String>:new()` already carries its explicit receiver
                   arguments on the parsed base.  Bind the declaration without
                   discarding those arguments; replacing it with a naked Vec
                   turns the return into Vec<T> and later instance calls cannot
                   infer T. */
                GroveType *t = callee->a->type;
                if (!t || t->kind != TYPE_GENERIC)
                    t = grove_type(scope->c, TYPE_NAMED, callee->a->span);
                t->name = sym->node->name;
                t->decl = sym->node;
                /* The receiver's explicit arguments are ordinary source types.
                   Resolve them before they seed method inference so a qualified
                   alias such as `Vec<ffi:Handle>:new()` has exactly the same
                   semantic identity as the declared local `Vec<ffi:Handle>`.
                   This is deliberately shared type validation, not a special
                   case for a collection, module, or ABI alias. */
                if (!grove_sema_type_exists(scope, t)) return info;
                callee->a->type = t;
                info.recv_type = t;
            }
        }
        info.recv = grove_sema_recv_name_from_static_base(callee->a);
        if (!info.recv_type) info.recv_type = grove_sema_static_base_type(scope->c, callee->a);
        info.has_recv = info.recv.data != NULL;
        return info;
    }
    if (callee->kind == AST_FIELD_ACCESS) {
        if (callee->extra.data) {
            info.namespace_call = true;
            info.namespace_path = callee->extra;
            return info;
        }
        /* Dot is value-field syntax. Module aliases are deliberately excluded
           here; check_expr emits E310 before call resolution can treat one as
           a namespace path. */
        GroveType *base = grove_sema_infer_expr_type(scope, callee->a);
        if (base) {
            info.recv = grove_sema_type_display_name(scope->c, base);
            info.recv_type = base;
            /* Structural receiver types such as pointers, slices and units do
               not have a nominal display name. They are still receivers: the
               normal signature matcher decides whether an extension applies. */
            info.has_recv = base != NULL;
            info.instance = true;
        }
        return info;
    }
    return info;
}

bool grove_sema_receiver_matches(Scope *scope, GroveStr declared_recv, GroveType *actual_recv_type) {
    if (!declared_recv.data || !actual_recv_type) return false;
    Sym *declared = grove_sema_lookup_type(scope, declared_recv);
    if (declared && declared->node && actual_recv_type->decl && declared->node == actual_recv_type->decl)
        return true;
    GroveStr actual_name = grove_sema_type_display_name(scope->c, actual_recv_type);
    if (actual_name.data && grove_str_eq(declared_recv, actual_name)) return true;
    GroveType sig_ty = {0};
    sig_ty.kind = TYPE_NAMED;
    sig_ty.name = declared_recv;
    return grove_sema_type_satisfies_signature(scope, actual_recv_type, &sig_ty);
}

GroveType *grove_sema_infer_call_type(Scope *scope, GroveAst *call, GroveType *expected, GroveAst **target_out) {
    if (target_out) *target_out = NULL;
    CallInfo info = grove_sema_analyze_call(scope, call);
    GroveCompiler *c = scope->c;

    if (call && call->a && call->a->kind == AST_STATIC_ACCESS && info.has_recv) {
        GroveAst *en = (info.recv_type && info.recv_type->decl && info.recv_type->decl->kind == AST_ENUM)
                        ? info.recv_type->decl : grove_sema_find_enum_decl(c, info.recv);
        GroveAst *variant = en ? grove_sema_find_enum_variant_in(en, info.name) : NULL;
        if (variant) {
            if (target_out) *target_out = variant;
            GroveType *explicit_ty = grove_sema_static_base_type(c, call->a->a);
            InferCtx ic; grove_sema_infer_ctx_init(&ic, c, en);
            if (expected && (expected->kind == TYPE_NAMED || expected->kind == TYPE_GENERIC) && grove_str_eq(expected->name, info.recv))
                grove_sema_seed_bindings_from_explicit_type(&ic, expected);
            if (explicit_ty && explicit_ty->kind == TYPE_GENERIC)
                grove_sema_seed_bindings_from_explicit_type(&ic, explicit_ty);
            for (size_t i = 0; i < call->children.len && i < variant->children.len; ++i) {
                GroveAst *p = variant->children.items[i];
                GroveAst *arg = call->children.items[i];
                if (p->kind == AST_PARAM) {
                    GroveType *want = grove_sema_clone_type_with_bindings(c, p->type, &ic);
                    GroveType *actual = grove_sema_infer_generic_argument(scope, arg, want, &ic);
                    grove_sema_unify_generic_type(&ic, p->type, actual);
                }
            }
            GroveType *actual = grove_sema_actual_type_from_bindings(c, en, &ic);
            if (actual) return actual;
            if (expected && grove_str_eq(expected->name, info.recv)) return expected;
            if (explicit_ty) return explicit_ty;
            GroveType *ty = grove_type(c, TYPE_NAMED, call->span);
            ty->name = info.recv;
            return ty;
        }
    }

    GroveAst *best = NULL;
    GroveType *best_ret = NULL;
    GroveType *best_actual = NULL;
    int best_score = 1000000;

    /* Inherent methods retain their normal precedence.  Trait
       implementations are a second, statically-resolved candidate set; no
       trait name is special here. */
    int phase_count = info.has_recv ? 2 : 1;
    for (int phase = 0; phase < phase_count && !best; ++phase) {
        for (size_t mi = 0; mi < c->modules.len; ++mi) {
            GroveAst *m = c->modules.items[mi];
            if (info.namespace_call && !grove_sema_module_matches_use_path(m, info.namespace_path)) continue;
            for (size_t i = 0; i < m->children.len; ++i) {
                GroveAst *fn = m->children.items[i];
                if (fn->kind != AST_FUNCTION || !grove_str_eq(fn->name, info.name)) continue;
                bool trait_impl = fn->c && fn->c->kind == AST_TRAIT_IMPL;
                if (info.has_recv && ((phase == 0 && trait_impl) || (phase == 1 && !trait_impl))) continue;
                if (!info.has_recv && trait_impl) continue;
                if (!grove_sema_decl_visible_from(scope, fn)) continue;
            int lexical_distance = -1;
            if (!info.has_recv && !info.namespace_call) {
                lexical_distance = grove_sema_declaration_scope_distance(scope, fn);
                if (lexical_distance < 0) continue;
            }
            if (grove_sema_function_is_macro(fn)) continue;
            grove_sema_ensure_implicit_method_param_types(scope, fn);
                if (info.has_recv) {
                    if (trait_impl) {
                        if (!grove_sema_trait_impl_applies(scope, fn->c, info.recv_type)) continue;
                    } else if (!fn->extra.data || !grove_sema_receiver_matches(scope, fn->extra, info.recv_type)) {
                        continue;
                    }
                    if (fn->flag != info.instance) continue;
                } else if (fn->extra.data) continue;

            size_t explicit_count = call ? call->children.len : 0;
            size_t need = explicit_count + ((fn->flag && info.instance) ? 1 : 0);
            size_t fixed = grove_sema_function_value_param_count(fn);
            if ((!fn->is_variadic && fixed != need) || (fn->is_variadic && need < fixed)) continue;

            InferCtx ic; grove_sema_infer_ctx_init(&ic, c, fn);
            GroveType *receiver_explicit_ty = grove_sema_explicit_receiver_generic_args_on_call(call);
            GroveType *call_explicit_ty = grove_sema_explicit_call_generic_args_on_call(call);
            /* Generic arguments have two different meanings:
               - Vec<String>:new() belongs to the receiver/base type and binds
                 receiver generics from the start of the declaration list.
               - value.parse<I32>() belongs to the method itself and should bind
                 the first still-unbound generic after receiver inference.
               Keeping those paths separate prevents method generics from
               accidentally binding receiver generics. */
            if (receiver_explicit_ty && !grove_sema_seed_bindings_from_explicit_type(&ic, receiver_explicit_ty)) continue;

            int score = 0;
            size_t arg_offset = 0;
            if (fn->flag && info.instance) {
                GroveAst *p0 = grove_sema_function_value_param_at(fn, 0);
                GroveType *base = call && call->a && call->a->kind == AST_FIELD_ACCESS ? grove_sema_infer_expr_type_expected(scope, call->a->a, NULL) : NULL;
                if (info.recv_type && info.recv_type->kind == TYPE_GENERIC) grove_sema_seed_unbound_bindings_from_explicit_type(&ic, info.recv_type);
                int s = 0;
                /* Trait applicability already matched the receiver against the
                   implementation target in that implementation's lexical
                   module.  For a concrete target this is stronger than the
                   generic call scorer, which intentionally knows nothing
                   about implementation-local aliases such as `Bytes`.  A
                   generic trait target still binds its parameter normally. */
                bool concrete_trait_target = trait_impl &&
                    grove_sema_trait_impl_generic_param(fn->c) == NULL;
                if (!concrete_trait_target && p0 && p0->type)
                    s = grove_sema_generic_arg_score(&ic, base, call->a->a, p0->type);
                if (s >= 1000) continue;
                score += s;
                arg_offset = 1;
            }
            if (call_explicit_ty && !grove_sema_seed_unbound_bindings_from_explicit_type(&ic, call_explicit_ty)) continue;
            for (size_t ai = 0; call && ai < explicit_count; ++ai) {
                if (ai + arg_offset >= fixed) break;
                GroveAst *arg = call->children.items[ai];
                GroveAst *p = grove_sema_function_value_param_at(fn, ai + arg_offset);
                GroveType *want = p ? grove_sema_clone_type_with_bindings(c, p->type, &ic) : NULL;
                GroveType *at = grove_sema_infer_generic_argument(scope, arg, want, &ic);
                int s = grove_sema_generic_arg_score(&ic, at, arg, p ? p->type : NULL);
                if (s >= 1000) { score = 1000000; break; }
                score += s;
            }
            if (score >= 1000000 || ic.failed) continue;
            bool constraints_ok = true;
            for (size_t gi = 0; gi < ic.len; ++gi) {
                GroveAst *gp = grove_sema_generic_param_at(fn, gi);
                if (!gp || !ic.binds[gi].bound) continue;
                if (!grove_sema_generic_constraint_ok(scope, gp, ic.binds[gi].type)) { constraints_ok = false; break; }
            }
            if (!constraints_ok) continue;
            if (expected && fn->type) {
                grove_sema_unify_generic_type(&ic, fn->type, expected);
                if (ic.failed) continue;
            }
            GroveType *ret = grove_sema_clone_type_with_bindings(c, fn->type, &ic);
            if (ret && grove_sema_type_is_named(ret, "Self") && info.recv_type) ret = info.recv_type;
            if (grove_sema_type_contains_unbound_generic(&ic, ret) && expected) {
                grove_sema_unify_generic_type(&ic, fn->type, expected);
                ret = grove_sema_clone_type_with_bindings(c, fn->type, &ic);
            }
            if (expected && ret && !grove_sema_types_compatible(ret, NULL, expected)) continue;
            /* Functions from a nested lexical scope shadow declarations found
               through an outer scope.  Methods and namespace calls have an
               explicit receiver/path, so overload score alone is sufficient. */
            int ranked_score = score;
            if (lexical_distance >= 0) ranked_score += lexical_distance * 100;
            GroveType *candidate_actual = ic.len ? grove_sema_actual_type_from_bindings(c, fn, &ic) : NULL;
            if (ranked_score < best_score) {
                best = fn;
                best_ret = ret;
                best_actual = candidate_actual;
                best_score = ranked_score;
            }
            }
        }
    }

    if (call) call->call_actual = best_actual;

    if (!best && info.has_recv) {
        GroveAst *trait = NULL;
        GroveAst *impl = NULL;
        GroveAst *method = grove_sema_select_trait_method(scope, info.recv_type, info.name, &trait, &impl);
        if (method && method->kind == AST_TRAIT_METHOD) {
            /* A generic `T: Trait` call remains abstract until its enclosing
               function is specialized.  Preserve the trait signature here;
               LLVM resolves the same registry against concrete T later. */
            if (target_out) *target_out = method;
            if (call) { call->trait_decl = trait; call->trait_method = method; }
            GroveType *ret = method->type;
            if (ret && grove_sema_type_is_named(ret, "Self")) ret = info.recv_type;
            return ret;
        }
    }

    if (target_out) *target_out = best;
    return best ? best_ret : NULL;
}

bool grove_sema_is_operator_method_name(GroveStr name) {
    return grove_str_eq_c(name, "+") || grove_str_eq_c(name, "-") || grove_str_eq_c(name, "*") ||
           grove_str_eq_c(name, "/") || grove_str_eq_c(name, "%") || grove_str_eq_c(name, "^") ||
           grove_str_eq_c(name, "<<") || grove_str_eq_c(name, ">>") || grove_str_eq_c(name, "&") || grove_str_eq_c(name, "|") ||
           grove_str_eq_c(name, "==") || grove_str_eq_c(name, "!=") || grove_str_eq_c(name, "<") ||
           grove_str_eq_c(name, "<=") || grove_str_eq_c(name, ">") || grove_str_eq_c(name, ">=") ||
           grove_str_eq_c(name, "and") || grove_str_eq_c(name, "or") || grove_str_eq_c(name, "not");
}

GroveAst *grove_sema_make_operator_method_call(Scope *scope, GroveAst *bin) {
    if (!scope || !bin || bin->kind != AST_BINARY || !grove_sema_is_operator_method_name(bin->name)) return NULL;
    GroveAst *acc = grove_ast(scope->c, AST_FIELD_ACCESS, bin->span);
    acc->a = bin->a;
    acc->name = bin->name;
    GroveAst *call = grove_ast(scope->c, AST_CALL, bin->span);
    call->a = acc;
    grove_vec_push(&call->children, bin->b);
    return call;
}

GroveType *grove_sema_infer_operator_method_type(Scope *scope, GroveAst *bin, GroveAst **target_out) {
    if (target_out) *target_out = NULL;
    GroveAst *call = grove_sema_make_operator_method_call(scope, bin);
    if (!call) return NULL;
    GroveAst *target = NULL;
    GroveType *ret = grove_sema_infer_call_type(scope, call, NULL, &target);
    if (!ret || !target) return NULL;
    bin->c = target;
    bin->call_actual = call->call_actual;
    bin->type = ret;
    if (target_out) *target_out = target;
    return ret;
}

void grove_sema_diag_operator_not_defined(Scope *scope, GroveAst *bin, GroveType *a, GroveType *b) {
    GroveStr an = grove_sema_type_display_name(scope->c, a);
    GroveStr bn = grove_sema_type_display_name(scope->c, b);
    grove_diag(scope->c, GROVE_DIAG_ERROR, "E231", bin->span,
              "grove_sema_define a compatible operator method on the left-hand type or convert the operands explicitly",
              "operator '%.*s' is not defined for types %.*s and %.*s",
              (int)bin->name.len, bin->name.data,
              (int)an.len, an.data ? an.data : "?",
              (int)bn.len, bn.data ? bn.data : "?");
}

void grove_sema_sema_callee_parts(Scope *scope, GroveAst *callee) {
    if (!callee) return;
    if (callee->kind == AST_FIELD_ACCESS) {
        if (!callee->extra.data) {
            /* Calls normally analyze only their receiver. Check the syntactic
               field node first so `module.member()` cannot degrade into an
               unrelated "unknown name" diagnostic before E310 is emitted. */
            if (grove_sema_reject_dot_namespace_access(scope, callee)) return;
            grove_sema_sema_expr(scope, callee->a);
        }
        return;
    }
    if (callee->kind == AST_STATIC_ACCESS) {
        return;
    }
    if (callee->kind != AST_NAME) grove_sema_sema_expr(scope, callee);
}

static bool grove_sema_param_accepts_ephemeral_format_args(const GroveAst *param) {
    return param && param->type && grove_sema_type_is_named(param->type, "FormatArgs");
}

static void grove_sema_diag_format_method_missing(Scope *scope, GroveAst *call, CallInfo info) {
    if (!call || !call->extra.data || !info.recv_type) return;
    GroveStr ty = grove_sema_type_display_name(scope->c, info.recv_type);
    grove_diag(scope->c, GROVE_DIAG_ERROR, "E265", call->span,
               "implement the requested formatting trait for this type",
               "type `%.*s` does not support formatting specifier `{%.*s}`",
               (int)ty.len, ty.data ? ty.data : "?", (int)call->extra.len, call->extra.data);
}

void grove_sema_sema_call(Scope *scope, GroveAst *e) {
    size_t errors_before = scope->c->diags.len;
    grove_sema_sema_callee_parts(scope, e->a);
    for (size_t i = 0; i < e->children.len; ++i) { GroveAst *arg0 = e->children.items[i]; if (!arg0 || arg0->kind != AST_UNIT_FN) grove_sema_sema_expr(scope, arg0); }
    if (scope->c->diags.len != errors_before) return;

    GroveType *callee_fn_ty = grove_sema_infer_expr_type(scope, e->a);
    GroveAst *local_decl = e->a && e->a->kind == AST_NAME
        ? (e->a->binding_decl ? e->a->binding_decl : e->a->c) : NULL;
    bool generic_local = local_decl && local_decl->kind == AST_FUNCTION &&
        local_decl->is_local && grove_sema_generic_param_count(local_decl) != 0;
    if (callee_fn_ty && callee_fn_ty->kind == TYPE_FUNCTION && !generic_local) {
        if (callee_fn_ty->args.len != e->children.len) {
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E229", e->span, "call the unit with the exact number of arguments", "unit expects %zu argument(s), got %zu", callee_fn_ty->args.len, e->children.len);
            return;
        }
        for (size_t i = 0; i < e->children.len; ++i) {
            GroveAst *arg = e->children.items[i];
            GroveType *want = callee_fn_ty->args.items[i];
            if (arg && arg->ephemeral_format_args && !grove_sema_type_is_named(want, "FormatArgs")) {
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E269", arg->span,
                           "pass fmt.format_args(...) directly to a formatting sink", "fmt.FormatArgs is an ephemeral formatting value and cannot escape this statement");
            }
            if (!grove_sema_types_compatible(grove_sema_infer_expr_type_expected(scope, arg, want), arg, want))
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E230", arg->span, "pass a value compatible with the unit parameter", "unit argument %zu has incompatible type", i + 1);
            /* Inferring a lambda from its expected function type only fills
               its ABI signature. Its body still needs the ordinary semantic
               pass so calls captured inside a callback are resolved before
               verification and lowering. */
            if (arg && arg->kind == AST_UNIT_FN) grove_sema_sema_expr(scope, arg);
        }
        e->type = callee_fn_ty->elem;
        e->call_resolved = true;
        return;
    }

    GroveStr name = grove_sema_call_public_name(e);
    GroveAst *callee = e->a;
    if (callee && callee->kind == AST_NAME) {
        for (size_t mi = 0; mi < scope->c->modules.len; ++mi) {
            GroveAst *m = scope->c->modules.items[mi];
            for (size_t i = 0; i < m->children.len; ++i) {
                GroveAst *fn = m->children.items[i];
                if (fn->kind == AST_FUNCTION && grove_str_eq(fn->name, name) && grove_sema_declaration_scope_distance(scope, fn) >= 0 && grove_sema_function_is_macro(fn)) {
                    grove_diag(scope->c, GROVE_DIAG_ERROR, "E225", e->span, "macros are expanded before semantic analysis", "macro '%.*s' cannot be used as a runtime value", (int)name.len, name.data);
                    return;
                }
            }
        }
    }

    if (e->a && e->a->kind == AST_FIELD_ACCESS && grove_str_eq_c(e->a->name, "len") && e->children.len == 0) {
        GroveType *base = grove_sema_infer_expr_type(scope, e->a->a);
        /* Both slice and fixed-array lengths are structural and require no
           per-type stdlib method instantiation.  Array length is known from
           its type; slice length is read from the slice value at lowering. */
        if (base && (base->kind == TYPE_SLICE || base->kind == TYPE_ARRAY)) {
            e->type = grove_sema_make_type(scope->c, TYPE_USIZE, e->span);
            e->call_resolved = true;
            return;
        }
    }

    GroveAst *target = NULL;
    GroveType *call_ty = grove_sema_infer_call_type(scope, e, NULL, &target);
    if (call_ty) e->type = call_ty;
    if (target) e->c = target;
    if (!target) {
        CallInfo info = grove_sema_analyze_call(scope, e);
        if (e->extra.data && info.has_recv) {
            grove_sema_diag_format_method_missing(scope, e, info);
        } else if (grove_sema_callable_name_exists(scope, e)) {
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E229", e->span, "check argument count and types, or add an explicit cast", "no overload of '%.*s' accepts %zu argument(s)", (int)name.len, name.data, e->children.len);
        } else if (info.has_recv) {
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E226", e->span, "check the receiver, function name, and argument types", "no matching method or variant '%.*s:%.*s'", (int)info.recv.len, info.recv.data, (int)name.len, name.data);
        } else {
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E227", e->span, "declare the function or import a namespace that provides it", "no matching function '%.*s'", (int)name.len, name.data);
        }
        return;
    }

    /* The target is now fixed semantic information.  The backend must not
       repeat overload resolution or discover a different source declaration. */
    e->call_resolved = true;
    grove_sema_emit_decl_use_annotations(scope, target, e->span);

    if (target->kind == AST_VARIANT) {
        size_t payloads = 0;
        for (size_t i = 0; i < target->children.len; ++i) {
            GroveAst *payload = target->children.items[i];
            if (payload && payload->kind == AST_PARAM) ++payloads;
        }
        /* `Result:Ok()` is the canonical spelling for `Result<(), E>::Ok(())`.
           The concrete payload often becomes known only from the enclosing
           return/match type, so the target-only pass must leave a single
           omitted payload for expected-type inference below. */
        bool deferred_unit = payloads == 1 && e->children.len == 0;
        if (!deferred_unit && payloads != e->children.len) {
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E228", e->span,
                       "match the enum variant payload count",
                       "variant '%.*s' expects %zu argument(s), got %zu",
                       (int)target->name.len, target->name.data, payloads, e->children.len);
        }
        return;
    }

    if (target->kind == AST_TRAIT_METHOD) {
        size_t expected = grove_sema_function_value_param_count(target);
        size_t got = e->children.len + 1; /* receiver is the first trait parameter */
        if (expected != got) {
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E229", e->span,
                       "pass the arguments declared by the trait method", "trait method '%.*s' expects %zu argument(s), got %zu",
                       (int)target->name.len, target->name.data, expected ? expected - 1 : 0, e->children.len);
            return;
        }
        for (size_t i = 0; i < e->children.len; ++i) {
            GroveAst *arg = e->children.items[i];
            GroveAst *param = grove_sema_function_value_param_at(target, i + 1);
            GroveType *want = param ? param->type : NULL;
            if (arg && arg->ephemeral_format_args && !grove_sema_param_accepts_ephemeral_format_args(param)) {
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E269", arg->span,
                           "pass fmt.format_args(...) directly to a formatting sink", "fmt.FormatArgs is an ephemeral formatting value and cannot escape this statement");
                continue;
            }
            if (want && !grove_sema_types_compatible(grove_sema_infer_expr_type_expected(scope, arg, want), arg, want))
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E230", arg->span,
                           "pass a value compatible with the trait method parameter", "argument %zu for trait method '%.*s' has incompatible type",
                           i + 1, (int)target->name.len, target->name.data);
        }
        return;
    }

    size_t offset = target->flag ? 1 : 0;
    size_t expected = grove_sema_function_value_param_count(target);
    size_t got = e->children.len + offset;
    if ((!target->is_variadic && expected != got) || (target->is_variadic && got < expected)) {
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E229", e->span, target->is_variadic ? "pass at least the required fixed arguments before varargs" : "pass the exact number of required arguments", "function '%.*s' expects %s%zu argument(s), got %zu", (int)target->name.len, target->name.data, target->is_variadic ? "at least " : "", expected - offset, e->children.len);
        return;
    }
    CallInfo ci = grove_sema_analyze_call(scope, e);
    if (target->flag && offset) {
        GroveAst *self_param = grove_sema_function_value_param_at(target, 0);
        if (self_param && self_param->is_mut_ref && (!e->a || e->a->kind != AST_FIELD_ACCESS || !grove_sema_expr_is_lvalue(e->a->a))) {
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E231", e->span, "call mutating methods on a named mutable value, field, or indexed storage", "by-reference receiver for '%.*s' requires an lvalue", (int)target->name.len, target->name.data);
            return;
        }
        if (self_param && self_param->is_mut_ref) {
            GroveStr imm_name = {0};
            if (grove_sema_lvalue_roots_in_immutable_binding(scope, e->a ? e->a->a : NULL, &imm_name)) {
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E207", e->span,
                          "use var before calling a mutating method; const freezes nested fields too",
                          "cannot mutably borrow immutable binding '%.*s'", (int)imm_name.len, imm_name.data);
                return;
            }
        }
    }
    for (size_t i = 0; i < e->children.len; ++i) {
        GroveAst *arg = e->children.items[i];
        if (target->is_variadic && i + offset >= expected) continue;
        GroveAst *param = grove_sema_function_value_param_at(target, i + offset);
        if (arg && arg->ephemeral_format_args && !grove_sema_param_accepts_ephemeral_format_args(param)) {
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E269", arg->span,
                       "pass fmt.format_args(...) directly to a formatting sink", "fmt.FormatArgs is an ephemeral formatting value and cannot escape this statement");
            continue;
        }
        if (param && param->is_mut_ref && !grove_sema_expr_is_lvalue(arg)) {
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E232", arg->span, "pass a named mutable value, field, or indexed storage", "by-reference argument %zu for '%.*s' requires an lvalue", i + 1, (int)target->name.len, target->name.data);
            continue;
        }
        if (param && param->is_mut_ref) {
            GroveStr imm_name = {0};
            if (grove_sema_lvalue_roots_in_immutable_binding(scope, arg, &imm_name)) {
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E207", arg->span,
                          "use var before passing by reference; const freezes nested fields too",
                          "cannot mutably borrow immutable binding '%.*s'", (int)imm_name.len, imm_name.data);
                continue;
            }
        }
        if (grove_sema_generic_param_count(target) > 0) continue;
        GroveType *want = param ? grove_sema_substitute_type(scope->c, param->type, target, ci.recv_type) : NULL;
        GroveType *arg_ty = grove_sema_infer_expr_type_expected(scope, arg, want);
        if (arg && arg->kind == AST_UNIT_FN) grove_sema_sema_expr(scope, arg);
        if (param && want && !grove_sema_types_compatible(arg_ty, arg, want)) {
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E230", arg->span, "use a compatible value or an explicit cast", "argument %zu for '%.*s' has incompatible type", i + 1, (int)target->name.len, target->name.data);
        }
    }
}

bool grove_sema_sema_enum_constructor_expected(Scope *scope, GroveAst *call, GroveType *expected) {
    if (!call || call->kind != AST_CALL || !call->a || call->a->kind != AST_STATIC_ACCESS) return true;
    GroveStr enum_name = grove_sema_recv_name_from_static_base(call->a->a);
    GroveStr variant_name = call->a->name;
    GroveAst *en = grove_sema_find_enum_decl(scope->c, enum_name);
    if (!en) return true;
    GroveAst *variant = grove_sema_find_enum_variant(scope->c, enum_name, variant_name);
    if (!variant) {
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E251", call->span, "use one of the variants declared on this enum",
                  "enum %.*s has no variant %.*s", (int)enum_name.len, enum_name.data, (int)variant_name.len, variant_name.data);
        return false;
    }
    GroveType *actual_enum = expected && grove_str_eq(expected->name, enum_name) ? expected : grove_sema_static_base_type(scope->c, call->a->a);
    size_t payloads = 0;
    GroveAst *single_payload = NULL;
    for (size_t i = 0; i < variant->children.len; ++i) {
        GroveAst *payload = variant->children.items[i];
        if (payload && payload->kind == AST_PARAM) { ++payloads; single_payload = payload; }
    }
    /* Substitute enum generic arguments before deciding whether an omitted
       payload denotes unit. For Result<T, E>, the variant stores T in the
       declaration, but Result<(), String>:Ok() must be accepted here. */
    GroveType *single_actual = single_payload && actual_enum
        ? grove_sema_substitute_type(scope->c, single_payload->type, en, actual_enum)
        : (single_payload ? single_payload->type : NULL);
    bool unit_payload = payloads == 1 && single_actual && single_actual->kind == TYPE_UNIT;
    if (!(unit_payload && call->children.len == 0) && payloads != call->children.len) {
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E252", call->span, "call enum variants with the exact payload count",
                  "variant %.*s:%.*s expects %zu argument%s, got %zu",
                  (int)enum_name.len, enum_name.data, (int)variant_name.len, variant_name.data, payloads, payloads == 1 ? "" : "s", call->children.len);
        return false;
    }
    if (actual_enum && grove_sema_generic_param_count(en) && actual_enum->args.len != grove_sema_generic_param_count(en)) {
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E253", call->span, "add explicit generic arguments or an expected type",
                  "cannot infer generic arguments for %.*s", (int)enum_name.len, enum_name.data);
        return false;
    }
    for (size_t i = 0; i < call->children.len && i < variant->children.len; ++i) {
        GroveAst *p = variant->children.items[i];
        GroveType *want = grove_sema_substitute_type(scope->c, p->type, en, actual_enum);
        GroveAst *arg = call->children.items[i];
        if (!grove_sema_types_compatible(grove_sema_infer_expr_type(scope, arg), arg, want)) {
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E254", arg->span, "pass a payload value compatible with the selected variant",
                      "wrong payload type for %.*s:%.*s", (int)enum_name.len, enum_name.data, (int)variant_name.len, variant_name.data);
            return false;
        }
    }
    return true;
}
