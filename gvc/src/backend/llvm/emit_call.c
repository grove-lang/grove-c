#include "llvm_internal.h"

bool grove_llvm_is_local_compile_item(GroveAst *item) {
    return item && item->is_local &&
           (item->kind == AST_FUNCTION || item->kind == AST_STRUCT ||
            item->kind == AST_DATA || item->kind == AST_ENUM);
}

void grove_llvm_emit_local_block_declarations(Gen *g, GroveAst *block) {
    if (!block || block->kind != AST_BLOCK) return;
    for (size_t i = 0; i < block->children.len; ++i) {
        GroveAst *item = block->children.items[i];
        if (item && item->kind == AST_FUNCTION && item->is_local &&
            grove_llvm_generic_param_count_backend(item) == 0)
            grove_llvm_ensure_local_function_slot(g, item);
    }
    for (size_t i = 0; i < block->children.len; ++i) {
        GroveAst *item = block->children.items[i];
        if (item && item->kind == AST_FUNCTION && item->is_local &&
            grove_llvm_generic_param_count_backend(item) == 0)
            grove_llvm_emit_local_function_init(g, item);
    }
}

LLVMValueRef grove_llvm_emit_block_value(Gen *g, GroveAst *block, GroveType *expected) {
    if (!block || block->kind != AST_BLOCK) return NULL;
    size_t saved_locals = g->locals.len;
    size_t defer_floor = g->deferred.len;
    grove_llvm_emit_local_block_declarations(g, block);
    size_t n = block->children.len;
    if (!n) {
        grove_llvm_emit_deferred_from(g, defer_floor);
        g->deferred.len = defer_floor;
        g->locals.len = saved_locals;
        return grove_llvm_zero_value(g, expected, grove_llvm_llvm_type(g, expected));
    }
    for (size_t i = 0; i + 1 < n; ++i) {
        GroveAst *item = block->children.items[i];
        if (item && item->kind == AST_DEFER) { grove_vec_push(&g->deferred, item); continue; }
        if (!grove_llvm_is_local_compile_item(item)) grove_llvm_emit_stmt(g, item);
        if (g->b && LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(g->b))) break;
    }
    GroveAst *last = block->children.items[n - 1];
    LLVMValueRef out = NULL;
    if (last && last->kind == AST_DEFER) {
        grove_vec_push(&g->deferred, last);
        out = grove_llvm_zero_value(g, expected, grove_llvm_llvm_type(g, expected));
    } else if (!last) out = grove_llvm_zero_value(g, expected, grove_llvm_llvm_type(g, expected));
    else if (grove_llvm_is_local_compile_item(last)) out = grove_llvm_zero_value(g, expected, grove_llvm_llvm_type(g, expected));
    else if (last->kind == AST_EXPR_STMT && last->flag) out = grove_llvm_emit_expr_expected(g, last->a, expected);
    else if ((last->kind == AST_IF || last->kind == AST_COMPTIME_IF || last->kind == AST_WHEN) && last->flag) out = grove_llvm_emit_expr_expected(g, last, expected);
    else { grove_llvm_emit_stmt(g, last); out = grove_llvm_zero_value(g, expected, grove_llvm_llvm_type(g, expected)); }
    if (!g->b || !LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(g->b))) grove_llvm_emit_deferred_from(g, defer_floor);
    g->deferred.len = defer_floor;
    g->locals.len = saved_locals;
    return out;
}

LLVMValueRef grove_llvm_emit_if_expr(Gen *g, GroveAst *e) {
    GroveType *bt = grove_llvm_subst_type_current(g, e->type ? e->type : grove_llvm_expr_type(g, e));
    if (!bt || bt->kind == TYPE_UNIT) { grove_llvm_emit_stmt(g, e); return NULL; }
    LLVMTypeRef ty = grove_llvm_llvm_type(g, bt);
    LLVMValueRef cond = grove_llvm_emit_expr(g, e->a);
    if (!cond) return NULL;
    cond = grove_llvm_cast_value_typed(g, cond, grove_llvm_expr_type(g, e->a), LLVMInt1TypeInContext(g->ctx), grove_type(g->c, TYPE_BOOL, e->span), "ifexpr.cond");
    LLVMBasicBlockRef thenbb = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "ifexpr.then");
    LLVMBasicBlockRef elsebb = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "ifexpr.else");
    LLVMBasicBlockRef endbb = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "ifexpr.end");
    LLVMBuildCondBr(g->b, cond, thenbb, elsebb);

    LLVMPositionBuilderAtEnd(g->b, thenbb);
    LLVMValueRef tv = grove_llvm_emit_block_value(g, e->b, bt);
    LLVMBasicBlockRef then_end = LLVMGetInsertBlock(g->b);
    bool then_term = LLVMGetBasicBlockTerminator(then_end) != NULL;
    if (!then_term) LLVMBuildBr(g->b, endbb);

    LLVMPositionBuilderAtEnd(g->b, elsebb);
    LLVMValueRef ev = grove_llvm_emit_block_value(g, e->c, bt);
    LLVMBasicBlockRef else_end = LLVMGetInsertBlock(g->b);
    bool else_term = LLVMGetBasicBlockTerminator(else_end) != NULL;
    if (!else_term) LLVMBuildBr(g->b, endbb);

    LLVMPositionBuilderAtEnd(g->b, endbb);
    if (then_term && else_term) return grove_llvm_zero_value(g, bt, ty);
    LLVMValueRef phi = LLVMBuildPhi(g->b, ty, "ifexpr");
    if (!then_term && tv) LLVMAddIncoming(phi, &tv, &then_end, 1);
    if (!else_term && ev) LLVMAddIncoming(phi, &ev, &else_end, 1);
    return phi;
}

LLVMValueRef grove_llvm_emit_ternary_expr(Gen *g, GroveAst *e) {
    GroveType *value_type = grove_llvm_subst_type_current(g, e->type ? e->type : grove_llvm_expr_type(g, e));
    if (!value_type || value_type->kind == TYPE_UNIT) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E343", e->span,
                   "make both ternary branches produce a value", "ternary expression has no value type");
        return NULL;
    }
    LLVMTypeRef llvm_type = grove_llvm_llvm_type(g, value_type);
    LLVMValueRef condition = grove_llvm_emit_expr(g, e->a);
    if (!condition) return NULL;
    condition = grove_llvm_cast_value_typed(g, condition, grove_llvm_expr_type(g, e->a),
                                             LLVMInt1TypeInContext(g->ctx),
                                             grove_type(g->c, TYPE_BOOL, e->span), "ternary.cond");
    if (!condition) return NULL;
    LLVMBasicBlockRef then_block = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "ternary.then");
    LLVMBasicBlockRef else_block = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "ternary.else");
    LLVMBasicBlockRef end_block = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "ternary.end");
    LLVMBuildCondBr(g->b, condition, then_block, else_block);

    LLVMPositionBuilderAtEnd(g->b, then_block);
    LLVMValueRef then_value = grove_llvm_emit_expr_expected(g, e->b, value_type);
    LLVMBasicBlockRef then_end = LLVMGetInsertBlock(g->b);
    bool then_terminated = LLVMGetBasicBlockTerminator(then_end) != NULL;
    if (!then_terminated) LLVMBuildBr(g->b, end_block);

    LLVMPositionBuilderAtEnd(g->b, else_block);
    LLVMValueRef else_value = grove_llvm_emit_expr_expected(g, e->c, value_type);
    LLVMBasicBlockRef else_end = LLVMGetInsertBlock(g->b);
    bool else_terminated = LLVMGetBasicBlockTerminator(else_end) != NULL;
    if (!else_terminated) LLVMBuildBr(g->b, end_block);

    LLVMPositionBuilderAtEnd(g->b, end_block);
    if (then_terminated && else_terminated) return grove_llvm_zero_value(g, value_type, llvm_type);
    LLVMValueRef phi = LLVMBuildPhi(g->b, llvm_type, "ternary.value");
    if (!then_terminated && then_value) LLVMAddIncoming(phi, &then_value, &then_end, 1);
    if (!else_terminated && else_value) LLVMAddIncoming(phi, &else_value, &else_end, 1);
    return phi;
}

LLVMValueRef grove_llvm_emit_comptime_if_expr(Gen *g, GroveAst *e) {
    GroveAst *selected = grove_llvm_backend_select_comptime_branch(g, e);
    if (!selected) return NULL;
    GroveType *bt = grove_llvm_subst_type_current(g, e->type ? e->type : grove_llvm_expr_type(g, e));
    if (!bt || bt->kind == TYPE_UNIT) {
        grove_llvm_emit_stmt(g, selected);
        return NULL;
    }
    return grove_llvm_emit_block_value(g, selected, bt);
}

LLVMTypeRef grove_llvm_unit_call_type(Gen *g, GroveType *ft) {
    ft = grove_llvm_subst_type_current(g, ft);
    unsigned n = (unsigned)(1 + (ft ? ft->args.len : 0));
    LLVMTypeRef *args = malloc(sizeof(LLVMTypeRef) * n);
    args[0] = LLVMPointerTypeInContext(g->ctx, 0);
    for (unsigned i = 1; i < n; ++i) args[i] = grove_llvm_llvm_type(g, ft->args.items[i - 1]);
    LLVMTypeRef ret = grove_llvm_llvm_type(g, ft ? ft->elem : NULL);
    LLVMTypeRef fty = LLVMFunctionType(ret, args, n, false);
    free(args);
    return fty;
}

/* Invoke an already materialized closure.  Keeping this separate from the
   expression form lets a generic local function build a concrete closure at
   its call site without first storing an erased TYPE_FUNCTION value. */
static LLVMValueRef grove_llvm_emit_unit_call_value(Gen *g, GroveAst *e,
                                                     GroveType *ft,
                                                     LLVMValueRef clos) {
    if (!clos) return NULL;
    ft = grove_llvm_subst_type_current(g, ft);
    if (!ft || ft->kind != TYPE_FUNCTION || ft->args.len != e->children.len) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E518", e->span,
                  "the selected local function has a different parameter count",
                  "internal local closure call arity mismatch");
        return NULL;
    }
    LLVMValueRef env = LLVMBuildExtractValue(g->b, clos, 0, "unit.env");
    LLVMValueRef callp = LLVMBuildExtractValue(g->b, clos, 1, "unit.call");
    unsigned n = (unsigned)(1 + e->children.len);
    LLVMValueRef *args = malloc(sizeof(LLVMValueRef) * n);
    args[0] = env;
    for (unsigned i = 0; i < e->children.len; ++i) {
        args[i + 1] = grove_llvm_emit_expr_expected(g, e->children.items[i],
                                                     ft->args.items[i]);
        if (!args[i + 1]) { free(args); return NULL; }
    }
    LLVMTypeRef fty = grove_llvm_unit_call_type(g, ft);
    LLVMTypeRef ret = LLVMGetReturnType(fty);
    LLVMValueRef out = LLVMBuildCall2(g->b, fty, callp, args, n,
                                       LLVMGetTypeKind(ret) == LLVMVoidTypeKind ? "" : "unit.ret");
    free(args);
    return out;
}

LLVMValueRef grove_llvm_emit_unit_call(Gen *g, GroveAst *e, GroveType *ft) {
    LLVMValueRef clos = grove_llvm_emit_expr(g, e->a);
    return grove_llvm_emit_unit_call_value(g, e, ft, clos);
}

GroveStr grove_llvm_local_function_storage_name(Gen *g, GroveAst *fn) {
    if (!fn || !fn->is_local) return fn ? fn->name : (GroveStr){0};
    if (!fn->extra.data) return fn->name;
    char buf[256];
    int n = snprintf(buf, sizeof(buf), "__grove_local_%llu_%.*s",
                     (unsigned long long)fn->local_id,
                     (int)fn->name.len, fn->name.data);
    GroveStr out = { grove_arena_strndup(&g->c->arena, buf, (size_t)n), (size_t)n };
    return out;
}

Local *grove_llvm_ensure_local_function_slot(Gen *g, GroveAst *fn) {
    if (!g || !fn || !fn->is_local || !fn->value_type ||
        grove_llvm_generic_param_count_backend(fn) != 0) return NULL;
    GroveStr slot_name = grove_llvm_local_function_storage_name(g, fn);
    Local *existing = grove_llvm_find_local(g, slot_name);
    if (existing) return existing;
    GroveType *ft = grove_llvm_subst_type_current(g, fn->value_type);
    LLVMTypeRef ty = grove_llvm_llvm_type(g, ft);
    Local *l = grove_arena_alloc(&g->c->arena, sizeof(Local), _Alignof(Local));
    l->name = slot_name;
    l->ptr = LLVMBuildAlloca(g->b, ty, grove_str_to_c(&g->c->arena, slot_name));
    l->type = ty;
    l->grove_type = ft;
    l->decl = fn;
    l->immutable = true;
    grove_llvm_bind_local(g, l);
    return l;
}

void grove_llvm_emit_local_function_init(Gen *g, GroveAst *fn) {
    if (!fn || grove_llvm_generic_param_count_backend(fn) != 0) return;
    Local *slot = grove_llvm_ensure_local_function_slot(g, fn);
    if (!slot) return;
    GroveAst closure = {0};
    closure.kind = AST_UNIT_FN;
    closure.span = fn->span;
    closure.a = fn->a;
    closure.c = fn;
    closure.type = fn->value_type;
    closure.is_inline = fn->is_inline;
    for (size_t i = 0; i < fn->children.len; ++i) {
        GroveAst *p = fn->children.items[i];
        if (!p) continue;
        if (p->is_capture || grove_llvm_is_value_param(p)) grove_vec_push(&closure.children, p);
    }
    size_t cap_count = 0;
    for (size_t i = 0; i < closure.children.len; ++i)
        if (((GroveAst *)closure.children.items[i])->is_capture) cap_count++;
    closure.int_value = (long long)cap_count;
    LLVMValueRef value = grove_llvm_emit_unit_fn(g, &closure);
    if (value) LLVMBuildStore(g->b, value, slot->ptr);
    free(closure.children.items);
}

static LLVMValueRef grove_llvm_emit_local_generic_function_call(Gen *g,
                                                                  GroveAst *call,
                                                                  GroveAst *fn) {
    GroveType *actual = grove_llvm_call_specialization_actual(g, call, fn);
    if (!actual) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E520", call->span,
                  "supply concrete type arguments or arguments that infer every generic parameter",
                  "local generic function could not be specialized before lowering");
        return NULL;
    }

    GroveAst closure = {0};
    closure.kind = AST_UNIT_FN;
    closure.span = fn->span;
    closure.a = fn->a;
    closure.c = fn;
    closure.call_actual = actual;
    closure.type = grove_llvm_subst_type_for_decl(g, fn, actual, fn->value_type);
    closure.is_inline = fn->is_inline;
    for (size_t i = 0; i < fn->children.len; ++i) {
        GroveAst *p = fn->children.items[i];
        if (p && (p->is_capture || grove_llvm_is_value_param(p)))
            grove_vec_push(&closure.children, p);
    }
    size_t cap_count = 0;
    for (size_t i = 0; i < closure.children.len; ++i)
        if (((GroveAst *)closure.children.items[i])->is_capture) cap_count++;
    closure.int_value = (long long)cap_count;

    LLVMValueRef value = grove_llvm_emit_unit_fn(g, &closure);
    if (!value) { free(closure.children.items); return NULL; }

    GroveAst unit_call = {0};
    unit_call.kind = AST_CALL;
    unit_call.span = call->span;
    unit_call.type = grove_llvm_subst_type_for_decl(g, fn, actual, fn->type);
    if (fn->flag && call->a && call->a->kind == AST_FIELD_ACCESS)
        grove_vec_push(&unit_call.children, call->a->a);
    for (size_t i = 0; i < call->children.len; ++i)
        grove_vec_push(&unit_call.children, call->children.items[i]);
    LLVMValueRef out = grove_llvm_emit_unit_call_value(g, &unit_call, closure.type, value);
    free(unit_call.children.items);
    free(closure.children.items);
    return out;
}

LLVMValueRef grove_llvm_emit_local_function_call(Gen *g, GroveAst *call, GroveAst *fn) {
    if (grove_llvm_generic_param_count_backend(fn) != 0)
        return grove_llvm_emit_local_generic_function_call(g, call, fn);

    GroveAst callee = {0};
    callee.kind = AST_NAME;
    callee.span = call->a ? call->a->span : call->span;
    callee.name = grove_llvm_local_function_storage_name(g, fn);
    callee.type = fn->value_type;

    GroveAst unit_call = {0};
    unit_call.kind = AST_CALL;
    unit_call.span = call->span;
    unit_call.a = &callee;
    unit_call.type = fn->type;
    if (fn->flag && call->a && call->a->kind == AST_FIELD_ACCESS)
        grove_vec_push(&unit_call.children, call->a->a);
    for (size_t i = 0; i < call->children.len; ++i)
        grove_vec_push(&unit_call.children, call->children.items[i]);
    LLVMValueRef out = grove_llvm_emit_unit_call(g, &unit_call, fn->value_type);
    free(unit_call.children.items);
    return out;
}

LLVMValueRef grove_llvm_emit_unit_fn(Gen *g, GroveAst *e) {
    GroveAst *origin = e && e->c && e->c->kind == AST_FUNCTION ? e->c : NULL;
    GroveType *actual = e ? e->call_actual : NULL;
    GroveType *ft = origin && actual
        ? grove_llvm_subst_type_for_decl(g, origin, actual, e->type)
        : grove_llvm_subst_type_current(g, e ? e->type : NULL);
    if (!ft || ft->kind != TYPE_FUNCTION) return NULL;
    size_t cap_count = (size_t)e->int_value;
    LLVMTypeRef *env_fields = cap_count ? malloc(sizeof(LLVMTypeRef) * cap_count) : NULL;
    for (size_t i = 0; i < cap_count; ++i) {
        GroveAst *cap = e->children.items[i];
        GroveType *ct = grove_llvm_subst_type_current(g, cap->type ? cap->type : grove_llvm_expr_type(g, cap));
        env_fields[i] = cap->flag ? LLVMPointerTypeInContext(g->ctx, 0) : grove_llvm_llvm_type(g, ct);
    }
    LLVMTypeRef env_ty = LLVMStructTypeInContext(g->ctx, env_fields, (unsigned)cap_count, false);
    free(env_fields);
    LLVMValueRef env_alloca = LLVMBuildAlloca(g->b, env_ty, "unit.env.alloca");
    for (size_t i = 0; i < cap_count; ++i) {
        GroveAst *cap = e->children.items[i];
        GroveType *ct = grove_llvm_subst_type_current(g,
            cap->type ? cap->type : grove_llvm_expr_type(g, cap));
        LLVMValueRef gep = LLVMBuildStructGEP2(g->b, env_ty, env_alloca, (unsigned)i, "unit.cap.addr");
        LLVMValueRef val = NULL;
        if (cap->a) {
            /* Expression-backed captures are evaluated here, while the caller
               frame is active.  This preserves the source expression and its
               evaluation order without relying on a hidden caller binding. */
            val = grove_llvm_emit_expr_expected(g, cap->a, ct);
        } else {
            GroveAst name_ast = {0};
            name_ast.kind = AST_NAME;
            name_ast.name = cap->name;
            name_ast.span = cap->span;
            /* Lexical captures retain the declaration edge selected by sema.
               Never fall back to a spelling-only lookup when a shadowed name
               crosses a generated closure boundary. */
            name_ast.binding_decl = cap->binding_decl ? cap->binding_decl : cap->c;
            name_ast.c = name_ast.binding_decl;
            GroveAst *capture_origin = cap->binding_decl ? cap->binding_decl : cap->c;
            if (capture_origin && capture_origin->kind == AST_FUNCTION && capture_origin->is_local)
                name_ast.name = grove_llvm_local_function_storage_name(g, capture_origin);
            val = cap->flag ? grove_llvm_emit_lvalue(g, &name_ast) : grove_llvm_emit_expr(g, &name_ast);
        }
        if (val) LLVMBuildStore(g->b, val, gep);
    }

    static unsigned unit_id = 0;
    char fname[128];
    snprintf(fname, sizeof(fname), "__grove_unit_%u", unit_id++);
    LLVMTypeRef fty = grove_llvm_unit_call_type(g, ft);
    LLVMValueRef fn = LLVMAddFunction(g->mod, fname, fty);
    LLVMSetLinkage(fn, LLVMInternalLinkage);
    if (e->is_inline) {
        unsigned attr_kind = LLVMGetEnumAttributeKindForName("alwaysinline", 12);
        LLVMAddAttributeAtIndex(fn, LLVMAttributeFunctionIndex,
            LLVMCreateEnumAttribute(g->ctx, attr_kind, 0));
    }

    LLVMValueRef saved_fn = g->current_fn;
    LLVMBasicBlockRef saved_bb = LLVMGetInsertBlock(g->b);
    GroveType *saved_ret = g->current_return_type;
    GroveVec saved_locals = g->locals;
    GroveVec saved_frame_locals = g->frame_locals;
    GroveAst *saved_subst_decl = g->subst_decl;
    GroveType *saved_subst_actual = g->subst_actual;
    /* A nested function is a distinct LLVM frame.  Its lexical table and its
       declaration-to-storage table both begin empty; only explicit environment
       fields and parameters are registered below. */
    g->locals = (GroveVec){0};
    g->frame_locals = (GroveVec){0};
    if (origin && actual) {
        g->subst_decl = origin;
        g->subst_actual = actual;
    }
    g->current_fn = fn;
    g->current_return_type = ft->elem;
    LLVMBasicBlockRef entry = LLVMAppendBasicBlockInContext(g->ctx, fn, "entry");
    LLVMPositionBuilderAtEnd(g->b, entry);
    LLVMValueRef env_param = LLVMGetParam(fn, 0);

    for (size_t i = 0; i < cap_count; ++i) {
        GroveAst *cap = e->children.items[i];
        GroveType *ct = grove_llvm_subst_type_current(g, cap->type);
        LLVMValueRef gep = LLVMBuildStructGEP2(g->b, env_ty, env_param, (unsigned)i, "unit.cap.gep");
        LLVMValueRef ptr = cap->flag ? LLVMBuildLoad2(g->b, LLVMPointerTypeInContext(g->ctx, 0), gep, "unit.cap.ref") : gep;
        Local *l = grove_arena_alloc(&g->c->arena, sizeof(Local), _Alignof(Local));
        l->name = cap->name; l->ptr = ptr; l->type = grove_llvm_llvm_type(g, ct); l->grove_type = ct; l->decl = cap; l->immutable = !cap->flag;
        grove_llvm_bind_local(g, l);
    }
    for (size_t i = 0; i < ft->args.len; ++i) {
        GroveAst *param = e->children.items[cap_count + i];
        GroveType *pt = grove_llvm_subst_type_current(g, ft->args.items[i]);
        LLVMTypeRef pty = grove_llvm_llvm_type(g, pt);
        LLVMValueRef incoming = LLVMGetParam(fn, (unsigned)i + 1);
        if (param && param->a && param->a->kind == AST_TUPLE_PATTERN) {
            LLVMValueRef tuple_value = param->flag
                ? LLVMBuildLoad2(g->b, pty, incoming, "unit.tuple.param.load")
                : incoming;
            grove_llvm_bind_tuple_pattern_value(g, param->a, pt, tuple_value, false);
            continue;
        }
        LLVMValueRef slot = LLVMBuildAlloca(g->b, pty, grove_str_to_c(&g->c->arena, param->name));
        LLVMBuildStore(g->b, incoming, slot);
        Local *l = grove_arena_alloc(&g->c->arena, sizeof(Local), _Alignof(Local));
        l->name = param->name; l->ptr = slot; l->type = pty; l->grove_type = pt; l->decl = param; l->immutable = false;
        grove_llvm_bind_local(g, l);
    }
    if (ft->elem && ft->elem->kind != TYPE_UNIT) {
        LLVMValueRef rv = grove_llvm_emit_block_value(g, e->a, ft->elem);
        if (!LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(g->b)) && rv) LLVMBuildRet(g->b, rv);
    } else {
        grove_llvm_emit_stmt(g, e->a);
        if (!LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(g->b))) LLVMBuildRetVoid(g->b);
    }
    g->locals = saved_locals;
    g->frame_locals = saved_frame_locals;
    g->subst_decl = saved_subst_decl;
    g->subst_actual = saved_subst_actual;
    g->current_fn = saved_fn;
    g->current_return_type = saved_ret;
    LLVMPositionBuilderAtEnd(g->b, saved_bb);

    LLVMTypeRef clos_ty = grove_llvm_llvm_type(g, ft);
    LLVMValueRef clos = LLVMGetUndef(clos_ty);
    clos = LLVMBuildInsertValue(g->b, clos, env_alloca, 0, "unit.env");
    clos = LLVMBuildInsertValue(g->b, clos, fn, 1, "unit.call");
    return clos;
}

/* Structural intrinsics are emitted at their call site.  They are not normal
   monomorphized functions: `(T...)` and `[T; N]` describe an aggregate pattern,
   so there is no single ABI-level `T` argument that can specialize the method.
   Resolve a deferred trait requirement after substitution, then expand the
   intrinsic using the concrete aggregate receiver. */
static GroveAst *grove_llvm_structural_intrinsic_target(Gen *g, GroveAst *call) {
    if (!g || !call || !call->call_resolved || !call->c) return NULL;
    GroveAst *target = call->c;
    if (target->kind == AST_TRAIT_METHOD) {
        if (!call->a || call->a->kind != AST_FIELD_ACCESS) return NULL;
        GroveType *receiver = grove_llvm_subst_type_current(g,
            grove_llvm_expr_type(g, call->a->a));
        target = grove_llvm_select_concrete_trait_method(g, call, receiver,
                                                          target->name);
    }
    if (!target || target->kind != AST_FUNCTION) return NULL;
    GroveStr intrinsic = {0};
    if (!grove_llvm_has_attr_intrinsic(target, &intrinsic) ||
        !grove_str_eq_c(intrinsic, "grove.aggregate.recurse")) return NULL;
    return target;
}

LLVMValueRef grove_llvm_emit_call(Gen *g, GroveAst *e) {
    if (e && e->c && e->c->kind == AST_FUNCTION && e->c->is_local)
        return grove_llvm_emit_local_function_call(g, e, e->c);
    GroveType *callee_ty = grove_llvm_expr_type(g, e->a);
    if (callee_ty && callee_ty->kind == TYPE_FUNCTION) return grove_llvm_emit_unit_call(g, e, callee_ty);

    GroveAst *structural = grove_llvm_structural_intrinsic_target(g, e);
    if (structural) return grove_llvm_emit_aggregate_recurse(g, e, structural);

    FnSym *fs = grove_llvm_find_fn_for_call(g, e);
    if (!fs) {
        GroveStr name = grove_llvm_call_public_name(e);
        grove_diag(g->c, GROVE_DIAG_ERROR, "E538", e->span,
                  "the semantic call-target invariant was violated before LLVM lowering",
                  "validated call '%.*s' has no materializable function target",
                  (int)name.len, name.data ? name.data : "<call>");
        return NULL;
    }
    GroveStr intr = {0};
    if (grove_llvm_has_attr_intrinsic(fs->node, &intr)) {
        if (grove_str_eq_c(intr, "grove.aggregate.recurse"))
            return grove_llvm_emit_aggregate_recurse(g, e, fs->node);
        return grove_llvm_emit_intrinsic_call(g, intr, e, fs);
    }

    /*
       Materializing a call declares and queues its concrete callee instance,
       but must not emit that body here.  LLVM accepts forward declarations,
       and emitting recursively here turns the supposedly FIFO specialization
       pipeline back into a depth-first traversal whose behaviour depends on
       call order.  `grove_llvm_emit_reachable_functions()` consumes this queue after the
       current body is complete; functions discovered by that body append work
       at the tail.
    */

    LLVMTypeRef fty = LLVMGlobalGetValueType(fs->value);
    unsigned fixed_count = LLVMCountParamTypes(fty);
    LLVMTypeRef *param_tys = fixed_count ? malloc(sizeof(LLVMTypeRef) * fixed_count) : NULL;
    if (fixed_count) LLVMGetParamTypes(fty, param_tys);

    unsigned explicit_count = (unsigned)e->children.len;
    unsigned receiver_count = fs->node->flag ? 1u : 0u;
    unsigned total_count = receiver_count + explicit_count;
    if (!fs->node->is_variadic) total_count = fixed_count;
    LLVMValueRef *args = total_count ? malloc(sizeof(LLVMValueRef) * total_count) : NULL;
    unsigned ai = 0;

    if (fs->node->flag) {
        if (ai >= fixed_count) {
            grove_diag(g->c, GROVE_DIAG_ERROR, "E518", e->span, "the selected overload has a different ABI parameter count", "internal call arity mismatch");
            free(args); free(param_tys); return NULL;
        }
        GroveAst *p = grove_llvm_function_value_param_at(fs->node, 0);
        GroveType *want = grove_llvm_param_concrete_type(g, fs->node, fs->actual, p);
        if (p && p->flag) {
            if (p->is_mut_ref) args[ai] = grove_llvm_emit_lvalue(g, e->a->a);
            else {
                LLVMTypeRef ref_ty = grove_llvm_llvm_type(g, want);
                LLVMValueRef tmp = LLVMBuildAlloca(g->b, ref_ty, "self.readonly.tmp");
                LLVMBuildStore(g->b, grove_llvm_emit_expr_expected(g, e->a->a, want), tmp);
                args[ai] = tmp;
            }
        } else args[ai] = grove_llvm_emit_expr_expected(g, e->a->a, want);
        if (!args[ai]) { free(args); free(param_tys); return NULL; }
        if (LLVMTypeOf(args[ai]) != param_tys[ai]) {
            LLVMValueRef cv = grove_llvm_numeric_cast_typed(g, args[ai], grove_llvm_expr_type(g, e->a->a), param_tys[ai], want, "argcast");
            if (!cv || LLVMTypeOf(cv) != param_tys[ai]) {
                grove_diag(g->c, GROVE_DIAG_ERROR, "E517", e->a->span, "pass a mutable lvalue to a by-reference receiver or use a matching overload", "receiver type cannot be lowered for call");
                free(args); free(param_tys); return NULL;
            }
            args[ai] = cv;
        }
        ai++;
    }

    size_t fixed_value_params = grove_llvm_function_value_param_count(fs->node);
    for (size_t ci = 0; ci < e->children.len; ++ci) {
        GroveAst *arg = e->children.items[ci];
        if (ai < fixed_count) {
            GroveAst *p = grove_llvm_function_value_param_at(fs->node, ai);
            GroveType *want = grove_llvm_param_concrete_type(g, fs->node, fs->actual, p);
            args[ai] = p && p->flag ? grove_llvm_emit_lvalue(g, arg) : grove_llvm_emit_expr_expected(g, arg, want);
            if (!args[ai]) { free(args); free(param_tys); return NULL; }
            if (LLVMTypeOf(args[ai]) != param_tys[ai]) {
                LLVMValueRef cv = grove_llvm_numeric_cast_typed(g, args[ai], grove_llvm_expr_type(g, arg), param_tys[ai], want, "argcast");
                if (!cv || LLVMTypeOf(cv) != param_tys[ai]) {
                    grove_diag(g->c, GROVE_DIAG_ERROR, "E517", arg->span, "use an explicit conversion or a matching overload", "argument type cannot be lowered for call");
                    free(args); free(param_tys); return NULL;
                }
                args[ai] = cv;
            }
            ai++;
            continue;
        }

        if (!fs->node->is_variadic || ai < fixed_value_params) {
            grove_diag(g->c, GROVE_DIAG_ERROR, "E518", e->span, "the selected overload has a different ABI parameter count", "internal call arity mismatch");
            free(args); free(param_tys); return NULL;
        }
        args[ai] = grove_llvm_emit_c_vararg_expr(g, arg);
        if (!args[ai]) { free(args); free(param_tys); return NULL; }
        ai++;
    }

    if ((!fs->node->is_variadic && ai != fixed_count) || (fs->node->is_variadic && ai < fixed_count)) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E518", e->span, "the selected overload has a different ABI parameter count", "internal call arity mismatch");
        free(args); free(param_tys); return NULL;
    }
    LLVMTypeRef ret = LLVMGetReturnType(fty);
    const char *name = LLVMGetTypeKind(ret) == LLVMVoidTypeKind ? "" : "calltmp";
    LLVMValueRef r = LLVMBuildCall2(g->b, fty, fs->value, args, ai, name);
    if ((fs->node->is_extern || fs->node->is_export) && grove_llvm_ast_abi_is_c(fs->node)) LLVMSetInstructionCallConv(r, LLVMCCallConv);
    free(args); free(param_tys);
    return r;
}


static LLVMValueRef grove_llvm_emit_tuple_value(Gen *g, GroveAst *e) {
    GroveType *ty = grove_llvm_subst_type_current(g, grove_llvm_expr_type(g, e));
    if (!ty || ty->kind != TYPE_TUPLE) return NULL;
    LLVMTypeRef llvm_ty = grove_llvm_llvm_type(g, ty);
    LLVMValueRef out = LLVMGetUndef(llvm_ty);
    for (size_t i = 0; i < e->children.len; ++i) {
        LLVMValueRef field = grove_llvm_emit_expr_expected(g, e->children.items[i], ty->args.items[i]);
        if (!field) return NULL;
        out = LLVMBuildInsertValue(g->b, out, field, (unsigned)i, "tuple.field");
    }
    return out;
}

static LLVMValueRef grove_llvm_emit_array_value(Gen *g, GroveAst *e) {
    GroveType *ty = grove_llvm_subst_type_current(g, grove_llvm_expr_type(g, e));
    if (!ty || ty->kind != TYPE_ARRAY || !ty->elem) return NULL;
    LLVMTypeRef llvm_ty = grove_llvm_llvm_type(g, ty);
    LLVMValueRef out = LLVMGetUndef(llvm_ty);
    if (e->kind == AST_REPEATED_ARRAY) {
        /* Evaluate the source once, then duplicate the value into each field.
           This preserves the expression's side-effect count and keeps future
           Copy restrictions entirely in semantic analysis. */
        LLVMValueRef repeated = grove_llvm_emit_expr_expected(g, e->a, ty->elem);
        if (!repeated) return NULL;
        for (uint64_t i = 0; i < ty->length; ++i)
            out = LLVMBuildInsertValue(g->b, out, repeated, (unsigned)i, "array.repeat");
        return out;
    }
    for (size_t i = 0; i < e->children.len; ++i) {
        LLVMValueRef item = grove_llvm_emit_expr_expected(g, e->children.items[i], ty->elem);
        if (!item) return NULL;
        out = LLVMBuildInsertValue(g->b, out, item, (unsigned)i, "array.element");
    }
    return out;
}

static LLVMValueRef grove_llvm_emit_array_as_slice(Gen *g, GroveAst *e,
                                                     GroveType *array_ty,
                                                     GroveType *slice_ty) {
    if (!array_ty || array_ty->kind != TYPE_ARRAY || !slice_ty ||
        slice_ty->kind != TYPE_SLICE || !grove_llvm_type_same(array_ty->elem, slice_ty->elem))
        return NULL;
    LLVMTypeRef array_llvm_ty = grove_llvm_llvm_type(g, array_ty);
    LLVMValueRef array_ptr = grove_llvm_emit_lvalue(g, e);
    if (!array_ptr) {
        LLVMValueRef value = grove_llvm_emit_expr(g, e);
        if (!value) return NULL;
        array_ptr = LLVMBuildAlloca(g->b, array_llvm_ty, "array.slice.tmp");
        LLVMBuildStore(g->b, value, array_ptr);
    }
    LLVMValueRef zero = LLVMConstInt(LLVMInt32TypeInContext(g->ctx), 0, false);
    LLVMValueRef indices[2] = { zero, zero };
    LLVMValueRef first = LLVMBuildInBoundsGEP2(g->b, array_llvm_ty, array_ptr,
                                                indices, 2, "array.slice.ptr");
    LLVMTypeRef slice_llvm_ty = grove_llvm_llvm_type(g, slice_ty);
    LLVMValueRef out = LLVMGetUndef(slice_llvm_ty);
    out = LLVMBuildInsertValue(g->b, out, first, 0, "array.slice.insert.ptr");
    out = LLVMBuildInsertValue(g->b, out,
                               LLVMConstInt(LLVMInt64TypeInContext(g->ctx), array_ty->length, false),
                               1, "array.slice.insert.len");
    return out;
}

static bool grove_llvm_const_emission_active(const Gen *g, const GroveAst *decl) {
    for (size_t i = 0; g && i < g->const_emission_stack.len; ++i)
        if (g->const_emission_stack.items[i] == decl) return true;
    return false;
}

/* A source `const` has lexical immutability, not an artificial restriction to
   LLVM global-initializer syntax. Keep the zero-cost path for values LLVM can
   represent directly; otherwise substitute the already type-checked
   initializer into the use site and lower it as an ordinary expression.

   This is declaration-driven: it applies to every non-exported global const,
   regardless of its library, type, or initializer shape. Exported constants
   still need a real LLVM constant because object-file globals cannot execute
   initialization code. */
static LLVMValueRef grove_llvm_emit_global_const_value(Gen *g, GroveAst *use,
                                                        GroveAst *decl) {
    if (!decl || !decl->a) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E520", use ? use->span : (GroveSpan){0},
                  "initialize the constant before using it",
                  "constant '%.*s' has no initializer",
                  decl ? (int)decl->name.len : 0, decl ? decl->name.data : "");
        return NULL;
    }
    if (grove_llvm_const_emission_active(g, decl)) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E528", use ? use->span : decl->span,
                  "make global constant initializers acyclic",
                  "recursive constant initializer for '%.*s'", (int)decl->name.len,
                  decl->name.data);
        return NULL;
    }

    GroveType *const_type = decl->type ? decl->type : grove_llvm_expr_type(g, decl->a);
    if (!const_type && use) const_type = grove_llvm_expr_type(g, use);
    char *const_name = grove_llvm_global_const_name(g, decl);
    LLVMValueRef value = grove_llvm_const_init_value(g, decl->a, const_type, const_name);
    if (value) return value;

    grove_vec_push(&g->const_emission_stack, decl);
    value = grove_llvm_emit_expr_expected(g, decl->a, const_type);
    g->const_emission_stack.len--;
    return value;
}

LLVMValueRef grove_llvm_emit_expr(Gen *g, GroveAst *e) {
    if (!e) return NULL;
    switch (e->kind) {
        case AST_INT: return LLVMConstInt(LLVMInt64TypeInContext(g->ctx), e->int_value, true);
        case AST_FLOAT: return LLVMConstReal(LLVMDoubleTypeInContext(g->ctx), e->float_value);
        case AST_BOOL: return LLVMConstInt(LLVMInt1TypeInContext(g->ctx), e->flag ? 1 : 0, false);
        case AST_STRING: return grove_llvm_emit_string_as(g, e, grove_llvm_make_slice_u8(g, e->span));
        case AST_UNIT: return NULL;
        case AST_UNIT_FN: return grove_llvm_emit_unit_fn(g, e);
        case AST_IF: return grove_llvm_emit_if_expr(g, e);
        case AST_TRY: return grove_llvm_emit_try_expr(g, e);
        case AST_TERNARY: return grove_llvm_emit_ternary_expr(g, e);
        case AST_COMPTIME_IF: return grove_llvm_emit_comptime_if_expr(g, e);
        case AST_WHEN: return grove_llvm_emit_when_expr(g, e);
        case AST_NAME: {
            /* Imports preserve the original declaration identity on AST_NAME.
               Global constants have no local storage, so substitute their
               initializer at the use site. The backend keeps LLVM constants
               when possible and otherwise lowers a normal typed expression. */
            GroveAst *decl = e->binding_decl ? e->binding_decl : e->c;
            if (decl && decl->kind == AST_VAR && decl->is_const)
                return grove_llvm_emit_global_const_value(g, e, decl);

            Local *l = grove_llvm_find_local_for_use(g, e);
            if (l) {
                /* Unit has no LLVM value or storage.  It can still be bound
                   lexically (for example by a generic enum match) and used
                   in a unit-valued statement/block/return. */
                if (l->grove_type && grove_llvm_concrete_type_is_unit(l->grove_type)) return NULL;
                if (!l->ptr) {
                    grove_diag(g->c, GROVE_DIAG_ERROR, "E505", e->span,
                              "declare a value with runtime storage before reading it",
                              "lowered name '%.*s' has no runtime storage", (int)e->name.len, e->name.data);
                    return NULL;
                }
                return LLVMBuildLoad2(g->b, l->type, l->ptr, "loadtmp");
            }
            grove_diag(g->c, GROVE_DIAG_ERROR, "E505", e->span, "declare the name before lowering it", "unknown lowered name '%.*s'", (int)e->name.len, e->name.data);
            return NULL;
        }
        case AST_BINARY: return grove_llvm_emit_binary(g, e);
        case AST_UNARY: {
            LLVMValueRef v = grove_llvm_emit_expr(g, e->a);
            if (!v) return NULL;
            if (grove_str_eq_c(e->name, "-")) {
                LLVMTypeRef vt = LLVMTypeOf(v);
                if (grove_llvm_llvm_is_float(vt)) return LLVMBuildFNeg(g->b, v, "fnegtmp");
                if (grove_llvm_llvm_is_int(vt)) return LLVMBuildNeg(g->b, v, "negtmp");
                grove_diag(g->c, GROVE_DIAG_ERROR, "E533", e->span, "unary '-' requires a numeric value", "invalid unary '-' operand in backend");
                return NULL;
            }
            if (grove_str_eq_c(e->name, "not")) return LLVMBuildNot(g->b, v, "nottmp");
            if (grove_str_eq_c(e->name, "&")) return grove_llvm_emit_lvalue(g, e->a);
            if (grove_str_eq_c(e->name, "*")) {
                GroveType *elem = grove_llvm_expr_type(g, e);
                return LLVMBuildLoad2(g->b, grove_llvm_llvm_type(g, elem), v, "deref");
            }
            return v;
        }
        case AST_CAST: return grove_llvm_cast_value_typed(g, grove_llvm_emit_expr(g, e->a), grove_llvm_expr_type(g, e->a), grove_llvm_llvm_type(g, e->type), e->type, "casttmp");
        case AST_CALL:
            if (grove_llvm_call_enum_parts_backend(g, e, NULL, NULL, NULL)) return grove_llvm_emit_enum_constructor(g, e);
            if (e->a && e->a->kind == AST_FIELD_ACCESS && grove_str_eq_c(e->a->name, "len") && e->children.len == 0) {
                GroveType *base_ty = grove_llvm_expr_type(g, e->a->a);
                if (base_ty && base_ty->kind == TYPE_SLICE) {
                    LLVMValueRef slice = grove_llvm_emit_expr_expected(g, e->a->a, base_ty);
                    if (!slice) return NULL;
                    return LLVMBuildExtractValue(g->b, slice, 1, "slice.len");
                }
                if (base_ty && base_ty->kind == TYPE_ARRAY)
                    return LLVMConstInt(LLVMInt64TypeInContext(g->ctx), base_ty->length, false);
            }
            return grove_llvm_emit_call(g, e);
        case AST_STRUCT_LITERAL: return grove_llvm_emit_struct_literal(g, e);
        case AST_TUPLE: return grove_llvm_emit_tuple_value(g, e);
        case AST_ARRAY_LITERAL:
        case AST_REPEATED_ARRAY:
            return grove_llvm_emit_array_value(g, e);
        case AST_INDEX: {
            GroveType *elem_ty = NULL;
            LLVMValueRef addr = grove_llvm_emit_index_address(g, e, &elem_ty);
            if (!addr || !elem_ty) return NULL;
            return LLVMBuildLoad2(g->b, grove_llvm_llvm_type(g, elem_ty), addr, "elem.load");
        }
        case AST_NUMERIC_FIELD_ACCESS: {
            GroveType *bt = grove_llvm_expr_type(g, e->a);
            if (!bt || bt->kind != TYPE_TUPLE || e->int_value >= bt->args.len) return NULL;
            LLVMValueRef base = grove_llvm_emit_expr_expected(g, e->a, bt);
            return base ? LLVMBuildExtractValue(g->b, base, (unsigned)e->int_value, "tuple.load") : NULL;
        }
        case AST_FIELD_ACCESS:
        case AST_STATIC_ACCESS: {
            /* Semantic analysis binds namespace constants to their declaration.
               The backend consumes that edge directly, whether the source used
               a namespace path (`linux:EINTR`) or a value field access. */
            if (e->c && e->c->kind == AST_VAR && e->c->is_const) {
                if (!e->c->a) {
                    grove_diag(g->c, GROVE_DIAG_ERROR, "E520", e->span,
                              "initialize the constant before using it", "constant '%.*s' has no initializer", (int)e->name.len, e->name.data);
                    return NULL;
                }
                return grove_llvm_emit_expr_expected(g, e->c->a, grove_llvm_expr_type(g, e));
            }
            if (e->kind == AST_STATIC_ACCESS) {
                grove_diag(g->c, GROVE_DIAG_ERROR, "E519", e->span,
                          "use a value field or a resolved namespace constant",
                          "unresolved static access '%.*s' reached backend", (int)e->name.len, e->name.data);
                return NULL;
            }
            GroveType *bt = grove_llvm_expr_type(g, e->a);
            GroveType *ft = NULL;
            int idx = grove_llvm_struct_field_index(g, bt, e->name, &ft);
            if (idx < 0) {
                grove_diag(g->c, GROVE_DIAG_ERROR, "E519", e->span, "field access requires a known struct or slice value", "unsupported field '%.*s' in backend", (int)e->name.len, e->name.data);
                return NULL;
            }
            LLVMValueRef base = grove_llvm_emit_expr_expected(g, e->a, bt);
            if (!base) return NULL;
            return LLVMBuildExtractValue(g->b, base, (unsigned)idx, "field.load");
        }
        default:
            grove_diag(g->c, GROVE_DIAG_ERROR, "E507", e->span, "this AST node is not valid where an rvalue is required", "invalid expression lowering");
            return NULL;
    }
}

LLVMValueRef grove_llvm_emit_expr_expected(Gen *g, GroveAst *e, GroveType *expected) {
    if (!e) return NULL;
    expected = grove_llvm_subst_type_current(g, expected);
    if (e->kind == AST_CALL && grove_llvm_call_enum_parts_backend(g, e, NULL, NULL, NULL)) return grove_llvm_emit_enum_constructor_as(g, e, expected);
    if (e->kind == AST_STRING) return grove_llvm_emit_string_as(g, e, expected);
    GroveType *actual = grove_llvm_subst_type_current(g, grove_llvm_expr_type(g, e));
    if (actual && actual->kind == TYPE_ARRAY && expected && expected->kind == TYPE_SLICE &&
        grove_llvm_type_same(actual->elem, expected->elem))
        return grove_llvm_emit_array_as_slice(g, e, actual, expected);
    LLVMValueRef v = grove_llvm_emit_expr(g, e);
    if (!v || !expected) return v;
    LLVMTypeRef dst = grove_llvm_llvm_type(g, expected);
    if (LLVMTypeOf(v) == dst) return v;
    LLVMValueRef cv = grove_llvm_numeric_cast_typed(g, v, grove_llvm_expr_type(g, e), dst, expected, "expectcast");
    if (cv && LLVMTypeOf(cv) == dst) return cv;
    grove_diag(g->c, GROVE_DIAG_ERROR, "E520", e->span, "select a compatible overload or add an explicit conversion", "expression cannot be lowered to the expected type");
    return NULL;
}
