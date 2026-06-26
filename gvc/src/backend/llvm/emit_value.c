#include "llvm_internal.h"

bool grove_llvm_llvm_type_is_floatish(LLVMTypeRef ty) {
    LLVMTypeKind k = LLVMGetTypeKind(ty);
    return k == LLVMFloatTypeKind || k == LLVMDoubleTypeKind || k == LLVMHalfTypeKind || k == LLVMFP128TypeKind;
}

LLVMValueRef grove_llvm_cast_value_typed(Gen *g, LLVMValueRef v, GroveType *src_bt, LLVMTypeRef dst, GroveType *dst_bt, const char *name) {
    if (!v || !dst) return NULL;
    LLVMTypeRef src = LLVMTypeOf(v);
    if (src == dst) return v;
    LLVMTypeKind sk = LLVMGetTypeKind(src);
    LLVMTypeKind dk = LLVMGetTypeKind(dst);
    GroveType *src_sem_ty = grove_llvm_subst_type_current(g, src_bt);
    GroveType *dst_sem_ty = grove_llvm_subst_type_current(g, dst_bt);
    bool src_unsigned = grove_llvm_type_is_unsigned_integer(src_sem_ty) || (src_sem_ty && src_sem_ty->kind == TYPE_BOOL);
    bool dst_unsigned = grove_llvm_type_is_unsigned_integer(dst_sem_ty) || (dst_sem_ty && dst_sem_ty->kind == TYPE_BOOL);

    if (sk == LLVMIntegerTypeKind && dk == LLVMIntegerTypeKind) {
        /* LLVMBuildIntCast2 needs the signedness of the SOURCE value for
           widening.  Grove used to always pass signed=true here, which made
           U8 -> U64 sign extension.  That corrupted byte assembly in rng.gv
           (random bytes >= 0x80 became 0xffffffffffffffxx) and produced the
           visible 20/40/60/80 RNG pattern. */
        return LLVMBuildIntCast2(g->b, v, dst, !src_unsigned, name);
    }
    if (sk == LLVMPointerTypeKind && dk == LLVMIntegerTypeKind) return LLVMBuildPtrToInt(g->b, v, dst, name);
    if (sk == LLVMIntegerTypeKind && dk == LLVMPointerTypeKind) return LLVMBuildIntToPtr(g->b, v, dst, name);
    if (grove_llvm_llvm_type_is_floatish(src) && grove_llvm_llvm_type_is_floatish(dst)) return LLVMBuildFPCast(g->b, v, dst, name);
    if (sk == LLVMIntegerTypeKind && grove_llvm_llvm_type_is_floatish(dst)) {
        return src_unsigned ? LLVMBuildUIToFP(g->b, v, dst, name) : LLVMBuildSIToFP(g->b, v, dst, name);
    }
    if (grove_llvm_llvm_type_is_floatish(src) && dk == LLVMIntegerTypeKind) {
        return dst_unsigned ? LLVMBuildFPToUI(g->b, v, dst, name) : LLVMBuildFPToSI(g->b, v, dst, name);
    }
    return v;
}

LLVMValueRef grove_llvm_cast_value(Gen *g, LLVMValueRef v, LLVMTypeRef dst, const char *name) {
    return grove_llvm_cast_value_typed(g, v, NULL, dst, NULL, name);
}

LLVMValueRef grove_llvm_emit_index_address(Gen *g, GroveAst *e, GroveType **elem_out) {
    if (!e || e->kind != AST_INDEX) return NULL;
    GroveType *base_ty = grove_llvm_subst_type_current(g, grove_llvm_expr_type(g, e->a));
    if (!base_ty || (base_ty->kind != TYPE_POINTER && base_ty->kind != TYPE_SLICE && base_ty->kind != TYPE_ARRAY)) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E523", e->span, "indexing requires a pointer, slice, or fixed array value", "unsupported index expression in backend");
        return NULL;
    }
    GroveType *elem_ty = base_ty->elem;
    if (elem_out) *elem_out = elem_ty;
    LLVMValueRef idx = grove_llvm_emit_expr(g, e->b);
    if (!idx) return NULL;
    idx = grove_llvm_cast_value_typed(g, idx, grove_llvm_expr_type(g, e->b),
                                      LLVMInt64TypeInContext(g->ctx),
                                      grove_type(g->c, TYPE_USIZE, e->span), "idx");
    if (base_ty->kind == TYPE_ARRAY) {
        LLVMTypeRef array_ty = grove_llvm_llvm_type(g, base_ty);
        LLVMValueRef array_ptr = grove_llvm_emit_lvalue(g, e->a);
        if (!array_ptr) {
            LLVMValueRef value = grove_llvm_emit_expr_expected(g, e->a, base_ty);
            if (!value) return NULL;
            array_ptr = LLVMBuildAlloca(g->b, array_ty, "array.index.tmp");
            LLVMBuildStore(g->b, value, array_ptr);
        }
        LLVMValueRef zero = LLVMConstInt(LLVMInt32TypeInContext(g->ctx), 0, false);
        LLVMValueRef indices[2] = { zero, idx };
        return LLVMBuildInBoundsGEP2(g->b, array_ty, array_ptr, indices, 2, "array.elem.addr");
    }
    LLVMValueRef ptr = NULL;
    if (base_ty->kind == TYPE_POINTER) {
        ptr = grove_llvm_emit_expr_expected(g, e->a, base_ty);
    } else {
        LLVMValueRef slice = grove_llvm_emit_expr_expected(g, e->a, base_ty);
        if (!slice) return NULL;
        ptr = LLVMBuildExtractValue(g->b, slice, 0, "slice.ptr");
    }
    if (!ptr) return NULL;
    LLVMValueRef indices[1] = { idx };
    return LLVMBuildInBoundsGEP2(g->b, grove_llvm_llvm_type(g, elem_ty), ptr, indices, 1, "elem.addr");
}

LLVMValueRef grove_llvm_emit_lvalue(Gen *g, GroveAst *e) {
    if (!e) return NULL;
    if (e->kind == AST_NAME) {
        Local *l = grove_llvm_find_local_for_use(g, e);
        if (!l) {
            grove_diag(g->c, GROVE_DIAG_ERROR, "E501", e->span, "the name was not materialized in the active function", "unknown storage '%.*s' reached backend", (int)e->name.len, e->name.data);
            return NULL;
        }
        return l->ptr;
    }
    if (e->kind == AST_INDEX) return grove_llvm_emit_index_address(g, e, NULL);
    if (e->kind == AST_NUMERIC_FIELD_ACCESS) {
        GroveType *bt = grove_llvm_expr_type(g, e->a);
        if (!bt || bt->kind != TYPE_TUPLE || e->int_value >= bt->args.len) return NULL;
        LLVMValueRef base_ptr = grove_llvm_emit_lvalue(g, e->a);
        return base_ptr ? LLVMBuildStructGEP2(g->b, grove_llvm_llvm_type(g, bt), base_ptr,
                                              (unsigned)e->int_value, "tuple.field.addr") : NULL;
    }
    if (e->kind == AST_FIELD_ACCESS) {
        GroveType *bt = grove_llvm_expr_type(g, e->a);
        GroveType *ft = NULL;
        int idx = grove_llvm_struct_field_index(g, bt, e->name, &ft);
        if (idx < 0) {
            grove_diag(g->c, GROVE_DIAG_ERROR, "E524", e->span, "field assignment requires a known struct or slice value", "unsupported field assignment '%.*s' in backend", (int)e->name.len, e->name.data);
            return NULL;
        }
        LLVMValueRef base_ptr = grove_llvm_emit_lvalue(g, e->a);
        if (base_ptr) {
            LLVMValueRef zero = LLVMConstInt(LLVMInt32TypeInContext(g->ctx), 0, false);
            LLVMValueRef field = LLVMConstInt(LLVMInt32TypeInContext(g->ctx), (unsigned)idx, false);
            LLVMValueRef indices[2] = { zero, field };
            return LLVMBuildInBoundsGEP2(g->b, grove_llvm_llvm_type(g, bt), base_ptr, indices, 2, "field.addr");
        }
    }
    if (e->kind == AST_UNARY && grove_str_eq_c(e->name, "*")) {
        return grove_llvm_emit_expr(g, e->a);
    }
    grove_diag(g->c, GROVE_DIAG_ERROR, "E502", e->span, "assign to named storage, fields, indexed elements, or pointer dereferences", "invalid assignment target");
    return NULL;
}

LLVMValueRef grove_llvm_emit_string_storage_ptr(Gen *g, GroveAst *e) {
    LLVMValueRef init = LLVMConstStringInContext(g->ctx, e->name.data ? e->name.data : "", (unsigned)e->name.len, false);
    LLVMValueRef gv = LLVMAddGlobal(g->mod, LLVMTypeOf(init), ".grove.str");
    LLVMSetInitializer(gv, init);
    LLVMSetGlobalConstant(gv, true);
    LLVMSetLinkage(gv, LLVMPrivateLinkage);
    LLVMValueRef zero = LLVMConstInt(LLVMInt32TypeInContext(g->ctx), 0, false);
    LLVMValueRef idx[2] = { zero, zero };
    return LLVMBuildInBoundsGEP2(g->b, LLVMTypeOf(init), gv, idx, 2, "str.ptr");
}

LLVMValueRef grove_llvm_emit_string_as(Gen *g, GroveAst *e, GroveType *dst) {
    LLVMValueRef ptr = grove_llvm_emit_string_storage_ptr(g, e);
    LLVMValueRef len = LLVMConstInt(LLVMInt64TypeInContext(g->ctx), e->name.len, false);
    if (grove_llvm_type_is_pointer_u8(dst)) return ptr;
    if (grove_llvm_type_is_slice_u8(dst)) {
        LLVMTypeRef ty = grove_llvm_llvm_type(g, dst);
        LLVMValueRef out = LLVMGetUndef(ty);
        out = LLVMBuildInsertValue(g->b, out, ptr, 0, "slice.ptr");
        out = LLVMBuildInsertValue(g->b, out, len, 1, "slice.len");
        return out;
    }
    if (grove_llvm_type_is_named(dst, "String")) {
        /* String:from([]U8) is a borrowed String view.  Literal conversion in
           an expected String context materializes that same public layout,
           without allocation and without a special case for any caller. */
        LLVMTypeRef ty = grove_llvm_llvm_type(g, dst);
        LLVMValueRef out = LLVMGetUndef(ty);
        LLVMTypeRef ptr_ty = LLVMStructGetTypeAtIndex(ty, 0);
        LLVMTypeRef len_ty = LLVMStructGetTypeAtIndex(ty, 1);
        LLVMTypeRef cap_ty = LLVMStructGetTypeAtIndex(ty, 2);
        LLVMTypeRef owned_ty = LLVMStructGetTypeAtIndex(ty, 3);
        out = LLVMBuildInsertValue(g->b, out, grove_llvm_cast_value(g, ptr, ptr_ty, "string.ptr"), 0, "string.ptr");
        out = LLVMBuildInsertValue(g->b, out, grove_llvm_cast_value(g, len, len_ty, "string.len"), 1, "string.len");
        out = LLVMBuildInsertValue(g->b, out, grove_llvm_cast_value(g, len, cap_ty, "string.cap"), 2, "string.cap");
        out = LLVMBuildInsertValue(g->b, out, LLVMConstInt(owned_ty, 0, false), 3, "string.borrowed");
        return out;
    }
    grove_diag(g->c, GROVE_DIAG_ERROR, "E520", e->span,
              "pass a string literal as []U8, convert it with String:from(...), or use a C *U8 parameter",
              "string literal cannot be lowered to the requested non-byte-slice type");
    return NULL;
}

bool grove_llvm_llvm_is_int(LLVMTypeRef t) { return t && LLVMGetTypeKind(t) == LLVMIntegerTypeKind; }

bool grove_llvm_llvm_is_float(LLVMTypeRef t) {
    if (!t) return false;
    LLVMTypeKind k = LLVMGetTypeKind(t);
    return k == LLVMHalfTypeKind || k == LLVMFloatTypeKind || k == LLVMDoubleTypeKind || k == LLVMFP128TypeKind;
}

unsigned grove_llvm_llvm_float_rank(LLVMTypeRef t) {
    LLVMTypeKind k = LLVMGetTypeKind(t);
    if (k == LLVMHalfTypeKind) return 16;
    if (k == LLVMFloatTypeKind) return 32;
    if (k == LLVMDoubleTypeKind) return 64;
    if (k == LLVMFP128TypeKind) return 128;
    return 0;
}

LLVMTypeRef grove_llvm_wider_numeric_type(Gen *g, LLVMTypeRef a, LLVMTypeRef b) {
    if (grove_llvm_llvm_is_float(a) || grove_llvm_llvm_is_float(b)) {
        unsigned ar = grove_llvm_llvm_float_rank(a), br = grove_llvm_llvm_float_rank(b);
        unsigned r = ar > br ? ar : br;
        if (r <= 16) return LLVMHalfTypeInContext(g->ctx);
        if (r <= 32) return LLVMFloatTypeInContext(g->ctx);
        if (r <= 64) return LLVMDoubleTypeInContext(g->ctx);
        return LLVMFP128TypeInContext(g->ctx);
    }
    if (grove_llvm_llvm_is_int(a) && grove_llvm_llvm_is_int(b)) {
        unsigned aw = LLVMGetIntTypeWidth(a), bw = LLVMGetIntTypeWidth(b);
        return LLVMIntTypeInContext(g->ctx, aw > bw ? aw : bw);
    }
    return a;
}

LLVMValueRef grove_llvm_numeric_cast_typed(Gen *g, LLVMValueRef v, GroveType *src_bt, LLVMTypeRef dst, GroveType *dst_bt, const char *name) {
    if (!v || !dst) return NULL;
    LLVMTypeRef src = LLVMTypeOf(v);
    if (src == dst) return v;
    if ((grove_llvm_llvm_is_int(src) || grove_llvm_llvm_is_float(src)) && (grove_llvm_llvm_is_int(dst) || grove_llvm_llvm_is_float(dst))) {
        return grove_llvm_cast_value_typed(g, v, src_bt, dst, dst_bt, name);
    }
    return grove_llvm_cast_value_typed(g, v, src_bt, dst, dst_bt, name);
}

LLVMValueRef grove_llvm_emit_operator_method_binary(Gen *g, GroveAst *e) {
    if (!e || !grove_llvm_is_operator_method_name_backend(e->name)) return NULL;
    GroveAst acc = {0};
    acc.kind = AST_FIELD_ACCESS;
    acc.span = e->span;
    acc.a = e->a;
    acc.name = e->name;
    GroveAst call = {0};
    call.kind = AST_CALL;
    call.span = e->span;
    call.a = &acc;
    call.c = e->c;
    /* This is a backend-owned adapter for an operator expression.  Its target
       was already selected by sema and stored on the original binary node;
       carry that fact into the temporary call node instead of asking codegen
       to resolve it again. */
    call.call_resolved = e->c != NULL;
    call.type = e->type;
    grove_vec_push(&call.children, e->b);
    FnSym *fs = grove_llvm_find_fn_for_call(g, &call);
    if (!fs) return NULL;
    call.c = fs->node;
    return grove_llvm_emit_call(g, &call);
}

GroveStr grove_llvm_backend_type_display(Gen *g, GroveType *t) {
    if (!t) return grove_llvm_backend_static_str("?");
    switch (t->kind) {
        case TYPE_UNIT: return grove_llvm_backend_static_str("()");
        case TYPE_BOOL: return grove_llvm_backend_static_str("Bool");
        case TYPE_I8: return grove_llvm_backend_static_str("I8");
        case TYPE_I16: return grove_llvm_backend_static_str("I16");
        case TYPE_I32: return grove_llvm_backend_static_str("I32");
        case TYPE_I64: return grove_llvm_backend_static_str("I64");
        case TYPE_I128: return grove_llvm_backend_static_str("I128");
        case TYPE_U8: return grove_llvm_backend_static_str("U8");
        case TYPE_U16: return grove_llvm_backend_static_str("U16");
        case TYPE_U32: return grove_llvm_backend_static_str("U32");
        case TYPE_U64: return grove_llvm_backend_static_str("U64");
        case TYPE_U128: return grove_llvm_backend_static_str("U128");
        case TYPE_USIZE: return grove_llvm_backend_static_str("USize");
        case TYPE_F32: return grove_llvm_backend_static_str("F32");
        case TYPE_F64: return grove_llvm_backend_static_str("F64");
        case TYPE_NAMED:
        case TYPE_GENERIC:
            return t->name.data ? t->name : grove_llvm_backend_static_str("?");
        default: break;
    }
    char buf[256] = {0};
    grove_llvm_append_type_sig(buf, sizeof(buf), t);
    return (GroveStr){ grove_arena_strndup(&g->c->arena, buf, strlen(buf)), strlen(buf) };
}
