#include "llvm_internal.h"

static LLVMValueRef grove_llvm_emit_try_branch(Gen *g, GroveAst *e) {
    GroveAst access = {0};
    access.kind = AST_FIELD_ACCESS;
    access.span = e->span;
    access.a = e->a;
    access.name = e->b ? e->b->name : (GroveStr){0};
    access.c = e->b;

    GroveAst call = {0};
    call.kind = AST_CALL;
    call.span = e->span;
    call.a = &access;
    call.c = e->b;
    call.call_resolved = true;
    call.type = e->value_type;
    return grove_llvm_emit_call(g, &call);
}

static LLVMValueRef grove_llvm_emit_try_from_residual(Gen *g, GroveAst *e,
                                                        Local *residual_local) {
    if (!g || !e || !e->c || !residual_local || !g->current_return_type) return NULL;
    GroveAst residual = {0};
    residual.kind = AST_NAME;
    residual.span = e->span;
    residual.name = residual_local->name;
    residual.type = residual_local->grove_type;

    /* A static protocol constructor still needs a typed base so normal
       generic-call inference can derive the implementation's receiver
       parameters from the enclosing function's return type. */
    GroveAst base = {0};
    base.kind = AST_NAME;
    base.span = e->span;
    base.name = g->current_return_type->name;
    base.type = g->current_return_type;

    GroveAst access = {0};
    access.kind = AST_STATIC_ACCESS;
    access.span = e->span;
    access.a = &base;
    access.name = e->c->name;
    access.c = e->c;

    GroveAst call = {0};
    call.kind = AST_CALL;
    call.span = e->span;
    call.a = &access;
    call.c = e->c;
    call.call_resolved = true;
    call.type = g->current_return_type;
    grove_vec_push(&call.children, &residual);
    LLVMValueRef out = grove_llvm_emit_call(g, &call);
    free(call.children.items);
    return out;
}

LLVMValueRef grove_llvm_emit_try_expr(Gen *g, GroveAst *e) {
    if (!g || !e || !e->a || !e->b || !e->c || !e->try_control_flow ||
        !e->try_break_variant || !e->try_continue_variant || !e->value_type ||
        !e->type || !e->try_residual_type) {
        if (g && e) grove_diag(g->c, GROVE_DIAG_ERROR, "E540", e->span,
                               "resolve the Try protocol before LLVM lowering",
                               "incomplete postfix '?' protocol metadata reached backend");
        return NULL;
    }

    GroveType *flow_type = grove_llvm_subst_type_current(g, e->value_type);
    GroveType *out_type = grove_llvm_subst_type_current(g, e->type);
    GroveType *residual_type = grove_llvm_subst_type_current(g, e->try_residual_type);
    if (!flow_type || !out_type || !residual_type) return NULL;

    LLVMValueRef flow_value = grove_llvm_emit_try_branch(g, e);
    if (!flow_value) return NULL;

    LLVMValueRef tag = LLVMBuildExtractValue(g->b, flow_value, 0, "try.tag");
    unsigned break_index = grove_llvm_enum_variant_index_backend(e->try_control_flow,
                                                                   e->try_break_variant);
    LLVMValueRef wants_break = LLVMConstInt(LLVMInt32TypeInContext(g->ctx), break_index, false);
    LLVMValueRef is_break = LLVMBuildICmp(g->b, LLVMIntEQ, tag, wants_break, "try.is_break");

    LLVMBasicBlockRef break_block = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "try.break");
    LLVMBasicBlockRef continue_block = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "try.continue");
    LLVMBasicBlockRef end_block = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "try.end");
    LLVMBuildCondBr(g->b, is_break, break_block, continue_block);

    LLVMPositionBuilderAtEnd(g->b, break_block);
    unsigned break_field = grove_llvm_enum_payload_field_offset_actual(
        g, e->try_control_flow, flow_type, e->try_break_variant, 0);
    LLVMValueRef residual_value = LLVMBuildExtractValue(g->b, flow_value, break_field, "try.residual");

    Local *residual_local = grove_arena_alloc(&g->c->arena, sizeof(Local), _Alignof(Local));
    char temporary[96];
    snprintf(temporary, sizeof(temporary), "__grove_try_residual_%p", (void *)e);
    residual_local->name = grove_llvm_backend_static_str(temporary);
    residual_local->grove_type = residual_type;
    residual_local->type = grove_llvm_llvm_type(g, residual_type);
    residual_local->immutable = true;
    residual_local->ptr = LLVMBuildAlloca(g->b, residual_local->type, "try.residual.slot");
    LLVMBuildStore(g->b, residual_value, residual_local->ptr);
    size_t locals_floor = g->locals.len;
    grove_llvm_bind_local(g, residual_local);
    LLVMValueRef returned = grove_llvm_emit_try_from_residual(g, e, residual_local);
    g->locals.len = locals_floor;
    if (!returned) return NULL;
    LLVMBuildRet(g->b, returned);

    LLVMPositionBuilderAtEnd(g->b, continue_block);
    bool unit = grove_llvm_concrete_type_is_unit(out_type);
    LLVMValueRef output = NULL;
    if (!unit) {
        unsigned continue_field = grove_llvm_enum_payload_field_offset_actual(
            g, e->try_control_flow, flow_type, e->try_continue_variant, 0);
        output = LLVMBuildExtractValue(g->b, flow_value, continue_field, "try.output");
    }
    LLVMBasicBlockRef continue_end = LLVMGetInsertBlock(g->b);
    LLVMBuildBr(g->b, end_block);

    LLVMPositionBuilderAtEnd(g->b, end_block);
    if (unit) return NULL;
    LLVMValueRef phi = LLVMBuildPhi(g->b, grove_llvm_llvm_type(g, out_type), "try.value");
    LLVMAddIncoming(phi, &output, &continue_end, 1);
    return phi;
}
