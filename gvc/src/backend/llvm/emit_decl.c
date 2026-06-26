#include "llvm_internal.h"
#include "../../sema/sema_internal.h"

bool grove_llvm_is_operator_method_name_backend(GroveStr name) {
    return grove_str_eq_c(name, "+") || grove_str_eq_c(name, "-") || grove_str_eq_c(name, "*") ||
           grove_str_eq_c(name, "/") || grove_str_eq_c(name, "%") || grove_str_eq_c(name, "^") ||
           grove_str_eq_c(name, "<<") || grove_str_eq_c(name, ">>") || grove_str_eq_c(name, "&") || grove_str_eq_c(name, "|") ||
           grove_str_eq_c(name, "==") || grove_str_eq_c(name, "!=") || grove_str_eq_c(name, "<") ||
           grove_str_eq_c(name, "<=") || grove_str_eq_c(name, ">") || grove_str_eq_c(name, ">=") ||
           grove_str_eq_c(name, "and") || grove_str_eq_c(name, "or") || grove_str_eq_c(name, "not");
}

void grove_llvm_append_encoded_symbol(char *buf, size_t cap, GroveStr s) {
    static const char *hex = "0123456789abcdef";
    size_t n = strlen(buf);
    for (size_t i = 0; i < s.len && n + 5 < cap; ++i) {
        unsigned char ch = (unsigned char)s.data[i];
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_') {
            buf[n++] = (char)ch;
        } else {
            buf[n++] = '_'; buf[n++] = 'o'; buf[n++] = hex[(ch >> 4) & 0xf]; buf[n++] = hex[ch & 0xf];
        }
    }
    buf[n] = '\0';
}

GroveAst *grove_llvm_find_attr(GroveAst *decl, const char *name) {
    for (size_t i = 0; decl && i < decl->children.len; ++i) {
        GroveAst *ch = decl->children.items[i];
        if (ch && ch->kind == AST_ATTR && ch->is_compiler_attr &&
            grove_str_eq_c(ch->name, name)) return ch;
    }
    return NULL;
}

bool grove_llvm_ast_abi_is_c(GroveAst *fn) {
    return fn && fn->abi.data && grove_str_eq_c(fn->abi, "C");
}

bool grove_llvm_ast_abi_is_grove(GroveAst *fn) {
    return !fn || !fn->abi.data || grove_str_eq_c(fn->abi, "Grove");
}

uint64_t grove_llvm_internal_module_id(GroveAst *fn) {
    /* Source paths are canonicalized by the module loader.  Internal Grove
       symbols need that module identity because a function name/signature is
       not globally unique across modules.  Export/extern symbols keep their
       requested ABI names below. */
    const unsigned char *p = (const unsigned char *)(fn && fn->span.path ? fn->span.path : "<unknown>");
    uint64_t h = UINT64_C(1469598103934665603);
    while (*p) { h ^= *p++; h *= UINT64_C(1099511628211); }
    return h;
}

char *grove_llvm_mangle(Gen *g, GroveAst *fn) {
    GroveAst *link = grove_llvm_find_attr(fn, "link_name");
    if (link && link->extra.data) return grove_arena_strndup(&g->c->arena, link->extra.data, link->extra.len);
    if (!fn->extra.data && grove_str_eq_c(fn->name, "main")) return grove_arena_strndup(&g->c->arena, "main", 4);
    if (fn->is_extern && grove_llvm_ast_abi_is_c(fn)) return grove_arena_strndup(&g->c->arena, fn->name.data, fn->name.len);
    char buf[1024];
    char recv[384] = {0};
    char name[384] = {0};
    if (fn->c && fn->c->kind == AST_TRAIT_IMPL) {
        grove_llvm_append_encoded_symbol(recv, sizeof(recv), fn->c->name);
        strncat(recv, "__for__", sizeof(recv) - strlen(recv) - 1);
    }
    if (fn->extra.data) grove_llvm_append_encoded_symbol(recv, sizeof(recv), fn->extra);
    grove_llvm_append_encoded_symbol(name, sizeof(name), fn->name);
    uint64_t module_id = grove_llvm_internal_module_id(fn);
    if (fn->extra.data) snprintf(buf, sizeof(buf), "V_m%016llx_%s_%c_%s", (unsigned long long)module_id, recv, fn->flag ? 'i' : 's', name);
    else snprintf(buf, sizeof(buf), "V_m%016llx_%s", (unsigned long long)module_id, name);
    for (size_t i = 0; i < fn->children.len; ++i) {
        GroveAst *p = fn->children.items[i];
        if (grove_llvm_is_value_param(p)) {
            if (p->flag) {
                size_t n = strlen(buf);
                snprintf(buf + n, sizeof(buf) - n, "_ref");
            }
            grove_llvm_append_type_sig(buf, sizeof(buf), grove_llvm_subst_type_current(g, p->type));
        }
    }
    return grove_arena_strndup(&g->c->arena, buf, strlen(buf));
}

/*
 * Backend name lookup used to be the only identity carried from sema to LLVM.
 * That is not sound once a macro synthesizes a closure: lexical `locals` are
 * deliberately reset while emitting the nested function, and source names can
 * also be shadowed.  Keep the declaration selected by sema as the primary
 * storage identity inside each active function frame.  The name lookup remains
 * only for backend-generated temporaries/pattern bindings which have no source
 * declaration node.
 */
void grove_llvm_bind_local(Gen *g, Local *local) {
    if (!g || !local) return;
    grove_vec_push(&g->locals, local);
    if (local->decl) grove_vec_push(&g->frame_locals, local);
}

Local *grove_llvm_find_local(Gen *g, GroveStr name) {
    if (!g) return NULL;
    for (size_t i = g->locals.len; i > 0; --i) {
        Local *l = g->locals.items[i - 1];
        if (grove_str_eq(l->name, name)) return l;
    }
    return NULL;
}

Local *grove_llvm_find_local_for_use(Gen *g, GroveAst *use) {
    if (!g || !use) return NULL;
    if (use->kind == AST_NAME) {
        GroveAst *decl = use->binding_decl ? use->binding_decl : use->c;
        if (decl) {
            for (size_t i = g->frame_locals.len; i > 0; --i) {
                Local *l = g->frame_locals.items[i - 1];
                if (!l || !l->decl) continue;
                if (l->decl == decl) return l;
                /* Environment locals are represented by their capture
                   parameter in the nested frame.  Match the capture's
                   immutable source-declaration identity, not its name. */
                if (l->decl->is_capture &&
                    (l->decl->binding_decl ? l->decl->binding_decl : l->decl->c) == decl)
                    return l;
            }
        }
    }
    return grove_llvm_find_local(g, use->name);
}

bool grove_llvm_fn_is_macro_declaration(GroveAst *fn) { return fn && fn->kind == AST_MACRO; }

bool grove_llvm_is_entry_main(GroveAst *fn) {
    return fn && !fn->extra.data && grove_str_eq_c(fn->name, "main");
}

LLVMTypeRef grove_llvm_function_return_llvm_type(Gen *g, GroveAst *fn) {
    if (grove_llvm_is_entry_main(fn) && (!fn->type || fn->type->kind == TYPE_UNIT)) return LLVMInt32TypeInContext(g->ctx);
    return grove_llvm_llvm_type(g, fn->type);
}

LLVMValueRef grove_llvm_zero_i32(Gen *g) {
    return LLVMConstInt(LLVMInt32TypeInContext(g->ctx), 0, false);
}

bool grove_llvm_has_attr_intrinsic(GroveAst *fn, GroveStr *name) {
    GroveAst *a = grove_llvm_find_attr(fn, "intrinsic");
    if (!a) return false;
    if (name) *name = a->extra;
    return true;
}

bool grove_llvm_function_decl_registered(Gen *g, GroveAst *fn) {
    for (size_t i = 0; i < g->function_decls.len; ++i)
        if (g->function_decls.items[i] == fn) return true;
    return false;
}

void grove_llvm_register_function_decl(Gen *g, GroveAst *fn) {
    if (!fn || fn->kind != AST_FUNCTION || fn->is_local || grove_llvm_fn_is_macro_declaration(fn)) return;
    if (!grove_llvm_function_decl_registered(g, fn)) grove_vec_push(&g->function_decls, fn);
}

bool grove_llvm_type_contains_exact(GroveType *container, GroveType *needle) {
    if (!container || !needle) return false;
    if (grove_llvm_type_same_exact(container, needle)) return true;
    if (grove_llvm_type_contains_exact(container->elem, needle)) return true;
    for (size_t i = 0; i < container->args.len; ++i)
        if (grove_llvm_type_contains_exact(container->args.items[i], needle)) return true;
    return false;
}

bool grove_llvm_specialization_strictly_grows(GroveType *next, GroveType *previous) {
    if (!next || !previous || !grove_str_eq(next->name, previous->name) ||
        next->args.len != previous->args.len) return false;
    bool grew = false;
    for (size_t i = 0; i < next->args.len; ++i) {
        GroveType *n = next->args.items[i];
        GroveType *p = previous->args.items[i];
        if (grove_llvm_type_same_exact(n, p)) continue;
        if (!grove_llvm_type_contains_exact(n, p)) return false;
        grew = true;
    }
    return grew;
}

FnSym *grove_llvm_current_emitting_instance(Gen *g) {
    if (!g || !g->emission_stack.len) return NULL;
    return g->emission_stack.items[g->emission_stack.len - 1];
}

bool grove_llvm_reject_nonconvergent_specialization(Gen *g, GroveAst *fn, GroveType *actual) {
    if (!g || !fn || !actual) return false;
    for (FnSym *ancestor = grove_llvm_current_emitting_instance(g);
         ancestor;
         ancestor = ancestor->discovered_from) {
        if (ancestor->node != fn || !ancestor->actual) continue;
        if (!grove_llvm_specialization_strictly_grows(actual, ancestor->actual)) continue;
        grove_diag(g->c, GROVE_DIAG_ERROR, "E536", fn->span,
                  "a generic recursive call must reuse an existing specialization or reach a non-recursive base case",
                  "non-convergent generic specialization: '%.*s' requires a larger instance of itself",
                  (int)fn->name.len, fn->name.data);
        return true;
    }
    return false;
}

bool grove_llvm_type_mentions_decl_generic(GroveAst *decl, GroveType *t) {
    if (!t) return false;
    if ((t->kind == TYPE_NAMED || t->kind == TYPE_GENERIC) &&
        grove_llvm_generic_param_index_backend(decl, t->name, NULL)) return true;
    if (grove_llvm_type_mentions_decl_generic(decl, t->elem)) return true;
    for (size_t i = 0; i < t->args.len; ++i)
        if (grove_llvm_type_mentions_decl_generic(decl, t->args.items[i])) return true;
    return false;
}

bool grove_llvm_actual_is_concrete_for_decl(GroveAst *fn, GroveType *actual) {
    if (!fn || grove_llvm_generic_param_count_backend(fn) == 0) return actual == NULL;
    if (!actual || actual->args.len != grove_llvm_generic_param_count_backend(fn)) return false;
    return !grove_llvm_type_mentions_decl_generic(fn, actual);
}

FnSym *grove_llvm_add_function_sym(Gen *g, GroveAst *fn, GroveType *actual, LLVMValueRef value) {
    FnSym *fs = grove_arena_alloc(&g->c->arena, sizeof(FnSym), _Alignof(FnSym));
    fs->name = fn->name;
    fs->recv = fn->extra;
    fs->value = value;
    fs->node = fn;
    fs->actual = actual;
    fs->discovered_from = grove_llvm_current_emitting_instance(g);
    grove_vec_push(&g->functions, fs);
    fs->queued = true;
    grove_vec_push(&g->pending_functions, fs);
    return fs;
}

bool grove_llvm_type_same_exact(GroveType *a, GroveType *b) {
    if (!a || !b) return a == b;
    if (a->kind != b->kind) return false;
    switch (a->kind) {
        case TYPE_FUNCTION:
            if (a->args.len != b->args.len) return false;
            for (size_t i = 0; i < a->args.len; ++i)
                if (!grove_llvm_type_same_exact(a->args.items[i], b->args.items[i])) return false;
            return grove_llvm_type_same_exact(a->elem, b->elem);
        case TYPE_POINTER:
        case TYPE_SLICE:
            return grove_llvm_type_same_exact(a->elem, b->elem);
        case TYPE_NAMED:
        case TYPE_GENERIC:
            if (!grove_str_eq(a->name, b->name) || a->args.len != b->args.len) return false;
            /* Names are display text. Once semantic resolution attached a
               declaration identity, never merge it with a same-spelled type
               from another module or with an unresolved parser placeholder. */
            if ((a->decl || b->decl) && a->decl != b->decl) return false;
            for (size_t i = 0; i < a->args.len; ++i)
                if (!grove_llvm_type_same_exact(a->args.items[i], b->args.items[i])) return false;
            return true;
        default:
            return true;
    }
}

bool grove_llvm_function_actual_same(GroveType *a, GroveType *b) {
    return grove_llvm_type_same_exact(a, b);
}

FnSym *grove_llvm_sym_for_node_actual(Gen *g, GroveAst *fn, GroveType *actual) {
    for (size_t i = 0; i < g->functions.len; ++i) {
        FnSym *f = g->functions.items[i];
        if (f->node == fn && grove_llvm_function_actual_same(f->actual, actual)) return f;
    }
    return NULL;
}

LLVMValueRef grove_llvm_declare_function_actual(Gen *g, GroveAst *fn, GroveType *actual) {
    if (grove_llvm_fn_is_macro_declaration(fn)) return NULL;
    grove_llvm_ensure_backend_implicit_method_param_types(g, fn);
    actual = actual ? grove_llvm_subst_type_current(g, actual) : NULL;
    if (!grove_llvm_actual_is_concrete_for_decl(fn, actual)) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E537", fn->span,
                  "provide enough concrete type information for this generic call",
                  "backend reached generic function '%.*s' without a concrete specialization",
                  (int)fn->name.len, fn->name.data);
        return NULL;
    }
    FnSym *existing = grove_llvm_sym_for_node_actual(g, fn, actual);
    if (existing) return existing->value;
    if (grove_llvm_reject_nonconvergent_specialization(g, fn, actual)) return NULL;

    GroveAst *saved_decl = g->subst_decl;
    GroveType *saved_actual = g->subst_actual;
    g->subst_decl = actual ? fn : NULL;
    g->subst_actual = actual;

    GroveVec param_types = {0};
    for (size_t i = 0; i < fn->children.len; ++i) {
        GroveAst *p = fn->children.items[i];
        if (grove_llvm_is_value_param(p)) grove_vec_push(&param_types, grove_llvm_param_abi_type(g, fn, actual, p));
    }
    LLVMTypeRef *args = NULL;
    if (param_types.len) {
        args = malloc(sizeof(LLVMTypeRef) * param_types.len);
        for (size_t i = 0; i < param_types.len; ++i) args[i] = param_types.items[i];
    }
    LLVMTypeRef ret = grove_llvm_function_return_llvm_type(g, fn);
    LLVMTypeRef ft = LLVMFunctionType(ret, args, (unsigned)param_types.len, fn->is_variadic);
    free(args);
    char *nm = grove_llvm_mangle(g, fn);
    LLVMValueRef v = LLVMAddFunction(g->mod, nm, ft);
    /* `pub` is a Grove module-visibility rule, not a linker ABI request.
       Keep only entry, export and extern functions externally visible; all
       ordinary functions receive internal linkage so the module optimizer can
       inline and eliminate dead code without changing the public ABI. */
    /* A declaration without a body can be a compiler intrinsic rather than
       source `extern`; LLVM still requires external/weak linkage for it. */
    bool abi_root = fn->is_export || fn->is_extern || !fn->a || grove_llvm_is_entry_main(fn);
    LLVMSetLinkage(v, abi_root ? LLVMExternalLinkage : LLVMInternalLinkage);
    if (fn->is_inline) {
        unsigned attr_kind = LLVMGetEnumAttributeKindForName("alwaysinline", strlen("alwaysinline"));
        if (attr_kind) {
            LLVMAttributeRef attr = LLVMCreateEnumAttribute(g->ctx, attr_kind, 0);
            LLVMAddAttributeAtIndex(v, LLVMAttributeFunctionIndex, attr);
        }
    }
    if ((fn->is_extern || fn->is_export) && grove_llvm_ast_abi_is_c(fn)) LLVMSetFunctionCallConv(v, LLVMCCallConv);
    grove_llvm_add_function_sym(g, fn, actual, v);

    g->subst_decl = saved_decl;
    g->subst_actual = saved_actual;
    return v;
}

GroveStr grove_llvm_recv_name_from_static_base(GroveAst *base) {
    GroveStr z = {0};
    if (!base) return z;
    if (base->kind == AST_NAME) return base->name;
    if (base->kind == AST_FIELD_ACCESS || base->kind == AST_STATIC_ACCESS) return base->name;
    return z;
}

GroveStr grove_llvm_call_public_name(GroveAst *call) {
    GroveStr z = {0};
    if (!call || call->kind != AST_CALL || !call->a) return z;
    GroveAst *c = call->a;
    if (c->kind == AST_NAME) return c->name;
    if (c->kind == AST_FIELD_ACCESS || c->kind == AST_STATIC_ACCESS) return c->name;
    return z;
}

GroveType *grove_llvm_static_base_type_backend(Gen *g, GroveAst *base) {
    if (!base) return NULL;
    if (base->kind == AST_NAME && base->type) return base->type;
    if (base->kind == AST_NAME) {
        GroveType *t = grove_type(g->c, TYPE_NAMED, base->span);
        t->name = base->name;
        return t;
    }
    return NULL;
}

GroveType *grove_llvm_explicit_call_generic_args_on_call_backend(GroveAst *call) {
    if (!call || !call->a) return NULL;
    GroveAst *callee = call->a;
    if (callee->kind == AST_NAME && callee->type && callee->type->kind == TYPE_GENERIC) return callee->type;
    if ((callee->kind == AST_STATIC_ACCESS || callee->kind == AST_FIELD_ACCESS) && callee->type && callee->type->kind == TYPE_GENERIC) return callee->type;
    return NULL;
}

GroveType *grove_llvm_explicit_receiver_generic_args_on_call_backend(GroveAst *call) {
    if (!call || !call->a) return NULL;
    GroveAst *callee = call->a;
    if ((callee->kind == AST_STATIC_ACCESS || callee->kind == AST_FIELD_ACCESS) && callee->a && callee->a->kind == AST_NAME && callee->a->type && callee->a->type->kind == TYPE_GENERIC) return callee->a->type;
    return NULL;
}

GroveType *grove_llvm_call_specialization_actual(Gen *g, GroveAst *call, GroveAst *fn) {
    if (!call || !fn || grove_llvm_generic_param_count_backend(fn) == 0) return NULL;
    /* Sema owns overload selection and generic inference.  Reusing its
       concrete instance avoids a second, backend-only inference pass whose
       answer could depend on lexical storage already lowered away. */
    if (call->call_actual && call->call_actual->decl == fn &&
        call->call_actual->args.len == grove_llvm_generic_param_count_backend(fn))
        return grove_llvm_subst_type_current(g, call->call_actual);
    size_t n = grove_llvm_generic_param_count_backend(fn);
    GroveType *binds[32] = {0};
    bool bound[32] = {0};
    if (n > 32) n = 32;

    GroveType *receiver_explicit_ty = grove_llvm_explicit_receiver_generic_args_on_call_backend(call);
    GroveType *call_explicit_ty = grove_llvm_explicit_call_generic_args_on_call_backend(call);
    if (receiver_explicit_ty) {
        receiver_explicit_ty = grove_llvm_subst_type_current(g, receiver_explicit_ty);
        grove_llvm_seed_from_actual_type_backend(g, fn, binds, bound, n, receiver_explicit_ty);
    }

    if (call->a && call->a->kind == AST_FIELD_ACCESS && fn->flag) {
        GroveType *recv = grove_llvm_subst_type_current(g, grove_llvm_expr_type(g, call->a->a));
        GroveAst *self_param = grove_llvm_function_value_param_at(fn, 0);
        if (recv && self_param && self_param->type)
            grove_llvm_unify_type_backend(g, fn, binds, bound, n, self_param->type, recv);
        if (recv && (recv->kind == TYPE_NAMED || recv->kind == TYPE_GENERIC))
            grove_llvm_seed_unbound_from_actual_type_backend(g, fn, binds, bound, n, recv);
    } else if (call->a && call->a->kind == AST_STATIC_ACCESS) {
        GroveType *base = grove_llvm_subst_type_current(g, grove_llvm_static_base_type_backend(g, call->a->a));
        if (base && (base->kind == TYPE_NAMED || base->kind == TYPE_GENERIC))
            grove_llvm_seed_from_actual_type_backend(g, fn, binds, bound, n, base);
    }
    if (call_explicit_ty) {
        call_explicit_ty = grove_llvm_subst_type_current(g, call_explicit_ty);
        grove_llvm_seed_unbound_from_actual_type_backend(g, fn, binds, bound, n, call_explicit_ty);
    }

    size_t offset = fn->flag ? 1 : 0;
    for (size_t ai = 0; ai < call->children.len; ++ai) {
        GroveAst *param = grove_llvm_function_value_param_at(fn, ai + offset);
        GroveAst *arg = call->children.items[ai];
        GroveType *at = grove_llvm_subst_type_current(g, grove_llvm_expr_type(g, arg));
        if (param && param->type && at)
            grove_llvm_unify_type_backend(g, fn, binds, bound, n, grove_llvm_subst_type_current(g, param->type), at);
    }
    if (call->type && fn->type)
        grove_llvm_unify_type_backend(g, fn, binds, bound, n,
                           grove_llvm_subst_type_current(g, fn->type),
                           grove_llvm_subst_type_current(g, call->type));

    GroveType *actual = grove_llvm_make_actual_from_bindings(g, fn, binds, bound, n, call->span);
    return grove_llvm_subst_type_current(g, actual);
}

int grove_llvm_arg_match_score(GroveType *arg, GroveAst *arg_ast, GroveType *param) {
    if (!param) return 1000;
    /* String literals are native []U8.  Only the C-compatible *U8 view needs
       a dedicated ABI adaptation; String construction is ordinary stdlib. */
    if (arg_ast && arg_ast->kind == AST_STRING && grove_llvm_type_is_pointer_u8(param)) return 1;
    if (!arg) return 50;
    if (grove_llvm_type_same(arg, param)) return 0;
    if (arg->kind == TYPE_ARRAY && param->kind == TYPE_SLICE &&
        grove_llvm_type_same(arg->elem, param->elem)) return 1;
    if (grove_llvm_type_is_numeric(arg) && grove_llvm_type_is_numeric(param)) return 4;
    return 1000;
}

static GroveAst *grove_llvm_scope_module_for_call(Gen *g, GroveAst *call) {
    if (!g || !call) return NULL;
    for (size_t i = 0; i < g->c->modules.len; ++i) {
        GroveAst *m = g->c->modules.items[i];
        if (m && m->span.path && call->span.path && strcmp(m->span.path, call->span.path) == 0) return m;
    }
    return g->c->modules.len ? g->c->modules.items[0] : NULL;
}

/* A trait requirement selected by sema can deliberately remain an
   AST_TRAIT_METHOD while its receiver is a generic parameter. Once LLVM
   reaches a monomorphized call the receiver is concrete, so this is the one
   backend boundary allowed to select the matching implementation. Keeping it
   here prevents individual emitters from constructing semantic Scope values
   or depending on sema-private declarations. */
GroveAst *grove_llvm_select_concrete_trait_method(Gen *g, GroveAst *callsite,
                                                   GroveType *receiver, GroveStr method_name) {
    if (!g || !receiver) return NULL;
    Scope scope = {
        .c = g->c,
        .syms = {0},
        .parent = NULL,
        .return_type = NULL,
        .function_name = {0},
        .receiver_name = {0},
        .strict = true,
        .module = grove_llvm_scope_module_for_call(g, callsite),
    };
    GroveAst *target = grove_sema_select_trait_method(&scope, receiver, method_name, NULL, NULL);
    grove_vec_free(&scope.syms);
    return target;
}

FnSym *grove_llvm_find_fn_for_call(Gen *g, GroveAst *call) {
    /* Source overload resolution belongs exclusively to semantic analysis.
       Concrete calls carry AST_FUNCTION.  A call through a generic trait bound
       carries the AST_TRAIT_METHOD signature and is selected again only after
       the enclosing specialization makes its receiver concrete. */
    if (!call || call->kind != AST_CALL || !call->a || !call->call_resolved || !call->c) return NULL;
    GroveAst *target = call->c;
    if (target->kind == AST_TRAIT_METHOD) {
        if (!call->a || call->a->kind != AST_FIELD_ACCESS) return NULL;
        GroveType *receiver = grove_llvm_subst_type_current(g, grove_llvm_expr_type(g, call->a->a));
        target = grove_llvm_select_concrete_trait_method(g, call, receiver, target->name);
        if (!target || target->kind != AST_FUNCTION) {
            GroveStr ty = grove_llvm_backend_type_display(g, receiver);
            grove_diag(g->c, GROVE_DIAG_ERROR, "E537", call->span,
                      "provide a concrete trait implementation for the specialized receiver type",
                      "trait method '%.*s' has no concrete implementation for '%.*s'",
                      (int)call->c->name.len, call->c->name.data, (int)ty.len, ty.data ? ty.data : "?");
            return NULL;
        }
    }
    if (target->kind != AST_FUNCTION) return NULL;

    GroveType *actual = grove_llvm_call_specialization_actual(g, call, target);
    if (grove_llvm_generic_param_count_backend(target) && !actual) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E537", call->span,
                  "provide concrete generic arguments or arguments that infer them",
                  "cannot infer a concrete specialization for '%.*s'",
                  (int)target->name.len, target->name.data);
        return NULL;
    }
    if (!grove_llvm_declare_function_actual(g, target, actual)) return NULL;
    return grove_llvm_sym_for_node_actual(g, target, actual);
}

GroveType *grove_llvm_expr_type(Gen *g, GroveAst *e) {
    if (!e) return NULL;
    switch (e->kind) {
        case AST_INT: return grove_type(g->c, TYPE_I32, e->span);
        case AST_FLOAT: return grove_type(g->c, TYPE_F64, e->span);
        case AST_BOOL: return grove_type(g->c, TYPE_BOOL, e->span);
        case AST_STRING: return grove_llvm_make_slice_u8(g, e->span);
        case AST_UNIT: return grove_type(g->c, TYPE_UNIT, e->span);
        case AST_UNIT_FN: return grove_llvm_subst_type_current(g, e->type);
        case AST_NAME: {
            Local *l = grove_llvm_find_local_for_use(g, e);
            if (l) return grove_llvm_subst_type_current(g, l->grove_type);
            /* Type recovery is semantic, never a lookup by spelling: this is
               useful for diagnostics and generic specialization if codegen is
               still about to report a missing storage invariant. */
            if (e->type) return grove_llvm_subst_type_current(g, e->type);
            GroveAst *decl = e->binding_decl ? e->binding_decl : e->c;
            if (decl && decl->type) return grove_llvm_subst_type_current(g, decl->type);
            return NULL;
        }
        case AST_CAST: return grove_llvm_subst_type_current(g, e->type);
        case AST_STRUCT_LITERAL: return grove_llvm_subst_type_current(g, e->type);
        case AST_TUPLE:
        case AST_ARRAY_LITERAL:
        case AST_REPEATED_ARRAY:
            return grove_llvm_subst_type_current(g, e->type);
        case AST_CALL: {
            GroveType *callee_ty = grove_llvm_expr_type(g, e->a);
            if (callee_ty && callee_ty->kind == TYPE_FUNCTION) return grove_llvm_subst_type_current(g, callee_ty->elem);
            GroveAst *en_for_call = NULL;
            GroveAst *variant_for_call = NULL;
            GroveType *base_for_call = NULL;
            if (grove_llvm_call_enum_parts_backend(g, e, &en_for_call, &variant_for_call, &base_for_call)) {
                if (e->type) return grove_llvm_subst_type_current(g, e->type);
                if (base_for_call) return grove_llvm_subst_type_current(g, base_for_call);
                GroveType *ty = grove_type(g->c, TYPE_NAMED, e->span);
                ty->name = en_for_call->name;
                return ty;
            }
            if (e->a && e->a->kind == AST_FIELD_ACCESS && grove_str_eq_c(e->a->name, "len") && e->children.len == 0) {
                GroveType *base = grove_llvm_expr_type(g, e->a->a);
                if (base && (base->kind == TYPE_SLICE || base->kind == TYPE_ARRAY)) return grove_type(g->c, TYPE_USIZE, e->span);
            }
            FnSym *f = grove_llvm_find_fn_for_call(g, e);
            return f ? grove_llvm_subst_type_for_decl(g, f->node, f->actual, f->node->type) : NULL;
        }
        case AST_NUMERIC_FIELD_ACCESS: {
            GroveType *bt = grove_llvm_expr_type(g, e->a);
            return bt && bt->kind == TYPE_TUPLE && e->int_value < bt->args.len
                ? grove_llvm_subst_type_current(g, bt->args.items[e->int_value]) : NULL;
        }
        case AST_FIELD_ACCESS:
        case AST_STATIC_ACCESS: {
            /* Namespace constants carry their declaration edge from semantic
               analysis.  `:` is the namespace/associated-item separator, so
               both access node kinds can arrive here without a module-name
               lookup in the backend. */
            if (e->c && e->c->kind == AST_VAR && e->c->is_const) {
                if (e->type) return grove_llvm_subst_type_current(g, e->type);
                if (e->c->type) return grove_llvm_subst_type_current(g, e->c->type);
            }
            if (e->kind == AST_STATIC_ACCESS) return NULL;
            GroveType *bt = grove_llvm_expr_type(g, e->a);
            GroveType *ft = NULL;
            if (grove_llvm_struct_field_index(g, bt, e->name, &ft) >= 0) return grove_llvm_subst_type_current(g, ft);
            return NULL;
        }
        case AST_INDEX: {
            GroveType *bt = grove_llvm_expr_type(g, e->a);
            if (bt && (bt->kind == TYPE_POINTER || bt->kind == TYPE_SLICE || bt->kind == TYPE_ARRAY)) return grove_llvm_subst_type_current(g, bt->elem);
            return NULL;
        }
        case AST_BINARY: {
            /* Semantic analysis records builtin comparison/logical results too;
               those operations have no method declaration edge in `c`. */
            if (e->type) return grove_llvm_subst_type_current(g, e->type);
            GroveType *a = grove_llvm_expr_type(g, e->a);
            GroveType *b = grove_llvm_expr_type(g, e->b);
            bool cmp = grove_str_eq_c(e->name, "==") || grove_str_eq_c(e->name, "!=") || grove_str_eq_c(e->name, "<") || grove_str_eq_c(e->name, "<=") || grove_str_eq_c(e->name, ">") || grove_str_eq_c(e->name, ">=");
            if (a && b && grove_llvm_type_is_numeric(a) && grove_llvm_type_is_numeric(b)) {
                if (cmp) return grove_type(g->c, TYPE_BOOL, e->span);
                if (a->kind == TYPE_F64 || b->kind == TYPE_F64) return grove_type(g->c, TYPE_F64, e->span);
                if (a->kind == TYPE_F32 || b->kind == TYPE_F32) return grove_type(g->c, TYPE_F32, e->span);
                if (a->kind == TYPE_I128 || b->kind == TYPE_I128 || a->kind == TYPE_U128 || b->kind == TYPE_U128) return grove_type(g->c, TYPE_I128, e->span);
                return grove_type(g->c, TYPE_I64, e->span);
            }
            return a;
        }
        case AST_UNARY: {
            if (grove_str_eq_c(e->name, "&")) {
                GroveType *p = grove_type(g->c, TYPE_POINTER, e->span);
                p->elem = grove_llvm_subst_type_current(g, grove_llvm_expr_type(g, e->a));
                return p;
            }
            if (grove_str_eq_c(e->name, "*")) {
                GroveType *p = grove_llvm_subst_type_current(g, grove_llvm_expr_type(g, e->a));
                return p && p->kind == TYPE_POINTER ? grove_llvm_subst_type_current(g, p->elem) : NULL;
            }
            return grove_llvm_subst_type_current(g, grove_llvm_expr_type(g, e->a));
        }
        case AST_TRY:
        case AST_TERNARY: return grove_llvm_subst_type_current(g, e->type ? e->type : grove_llvm_expr_type(g, e->b));
        case AST_IF:
        case AST_COMPTIME_IF: return grove_llvm_subst_type_current(g, e->type ? e->type : (e->b && e->b->children.len ? grove_llvm_expr_type(g, ((GroveAst*)e->b->children.items[e->b->children.len-1])->a) : NULL));
        default: return NULL;
    }
}
