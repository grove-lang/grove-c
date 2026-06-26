#include "llvm_internal.h"

LLVMValueRef grove_llvm_emit_slice_equality(Gen *g, LLVMValueRef a, LLVMValueRef b,
                                        GroveType *slice_ty, bool negate, GroveSpan span) {
    if (!slice_ty || slice_ty->kind != TYPE_SLICE || !slice_ty->elem) return NULL;
    LLVMTypeRef elem_ty = grove_llvm_llvm_type(g, slice_ty->elem);
    LLVMTypeKind elem_kind = LLVMGetTypeKind(elem_ty);
    bool elem_is_int = elem_kind == LLVMIntegerTypeKind;
    bool elem_is_ptr = elem_kind == LLVMPointerTypeKind;
    bool elem_is_float = grove_llvm_llvm_is_float(elem_ty);
    if (!elem_is_int && !elem_is_ptr && !elem_is_float) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E231", span,
                  "define equality for the element type before comparing slices of it",
                  "slice equality needs a scalar, floating-point, or pointer element type");
        return NULL;
    }

    LLVMValueRef aptr = LLVMBuildExtractValue(g->b, a, 0, "slice.eq.aptr");
    LLVMValueRef alen = LLVMBuildExtractValue(g->b, a, 1, "slice.eq.alen");
    LLVMValueRef bptr = LLVMBuildExtractValue(g->b, b, 0, "slice.eq.bptr");
    LLVMValueRef blen = LLVMBuildExtractValue(g->b, b, 1, "slice.eq.blen");
    LLVMValueRef lengths_equal = LLVMBuildICmp(g->b, LLVMIntEQ, alen, blen, "slice.eq.lengths");

    LLVMTypeRef i1 = LLVMInt1TypeInContext(g->ctx);
    LLVMTypeRef usize = LLVMTypeOf(alen);
    LLVMValueRef result = LLVMBuildAlloca(g->b, i1, "slice.eq.result");
    LLVMValueRef index = LLVMBuildAlloca(g->b, usize, "slice.eq.index");
    LLVMBuildStore(g->b, LLVMConstInt(usize, 0, false), index);

    LLVMBasicBlockRef len_ok = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "slice.eq.len_ok");
    LLVMBasicBlockRef no = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "slice.eq.no");
    LLVMBasicBlockRef cond = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "slice.eq.cond");
    LLVMBasicBlockRef body = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "slice.eq.body");
    LLVMBasicBlockRef yes = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "slice.eq.yes");
    LLVMBasicBlockRef done = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "slice.eq.done");

    LLVMBuildCondBr(g->b, lengths_equal, len_ok, no);
    LLVMPositionBuilderAtEnd(g->b, no);
    LLVMBuildStore(g->b, LLVMConstInt(i1, 0, false), result);
    LLVMBuildBr(g->b, done);

    LLVMPositionBuilderAtEnd(g->b, len_ok);
    LLVMBuildBr(g->b, cond);

    LLVMPositionBuilderAtEnd(g->b, cond);
    LLVMValueRef i = LLVMBuildLoad2(g->b, usize, index, "slice.eq.i");
    LLVMValueRef more = LLVMBuildICmp(g->b, LLVMIntULT, i, alen, "slice.eq.more");
    LLVMBuildCondBr(g->b, more, body, yes);

    LLVMPositionBuilderAtEnd(g->b, body);
    LLVMValueRef indices[1] = { i };
    LLVMValueRef ap = LLVMBuildInBoundsGEP2(g->b, elem_ty, aptr, indices, 1, "slice.eq.ap");
    LLVMValueRef bp = LLVMBuildInBoundsGEP2(g->b, elem_ty, bptr, indices, 1, "slice.eq.bp");
    LLVMValueRef av = LLVMBuildLoad2(g->b, elem_ty, ap, "slice.eq.av");
    LLVMValueRef bv = LLVMBuildLoad2(g->b, elem_ty, bp, "slice.eq.bv");
    LLVMValueRef same = elem_is_float
        ? LLVMBuildFCmp(g->b, LLVMRealOEQ, av, bv, "slice.eq.element")
        : LLVMBuildICmp(g->b, LLVMIntEQ, av, bv, "slice.eq.element");
    LLVMBasicBlockRef advance = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "slice.eq.advance");
    LLVMBuildCondBr(g->b, same, advance, no);

    LLVMPositionBuilderAtEnd(g->b, advance);
    LLVMValueRef next = LLVMBuildAdd(g->b, i, LLVMConstInt(usize, 1, false), "slice.eq.next");
    LLVMBuildStore(g->b, next, index);
    LLVMBuildBr(g->b, cond);

    LLVMPositionBuilderAtEnd(g->b, yes);
    LLVMBuildStore(g->b, LLVMConstInt(i1, 1, false), result);
    LLVMBuildBr(g->b, done);

    LLVMPositionBuilderAtEnd(g->b, done);
    LLVMValueRef out = LLVMBuildLoad2(g->b, i1, result, "slice.eq.out");
    return negate ? LLVMBuildNot(g->b, out, "slice.ne.out") : out;
}


static bool grove_llvm_fieldless_enum_equality(Gen *g, GroveType *left, GroveType *right) {
    if (!g || !left || !right || !grove_llvm_type_same(left, right)) return false;
    if (!(left->kind == TYPE_NAMED || left->kind == TYPE_GENERIC)) return false;
    GroveAst *en = grove_llvm_find_enum_decl_backend(g, left->name);
    if (!en) return false;
    for (size_t i = 0; i < en->children.len; ++i) {
        GroveAst *variant = en->children.items[i];
        if (variant && variant->kind == AST_VARIANT && variant->children.len != 0) return false;
    }
    return true;
}

/* `and` and `or` are control-flow operators, not eager bitwise operations.
   The parser/sema already guarantee Bool operands.  Lowering them through
   branches keeps the RHS unreachable when the LHS decides the result, which
   matters for bounds-sensitive calls and for every side effect in the RHS.
   This is deliberately expressed in terms of the operator's truth table;
   no library function, container, macro, or source spelling is special-cased. */
static LLVMValueRef grove_llvm_emit_logical_short_circuit(Gen *g, GroveAst *e) {
    if (!g || !e) return NULL;
    bool is_and = grove_str_eq_c(e->name, "and");
    if (!is_and && !grove_str_eq_c(e->name, "or")) return NULL;

    LLVMValueRef lhs = grove_llvm_emit_expr(g, e->a);
    if (!lhs) return NULL;
    LLVMTypeRef i1 = LLVMInt1TypeInContext(g->ctx);
    if (LLVMTypeOf(lhs) != i1) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E503", e->span,
                  "logical operands must lower to Bool values",
                  "logical operator '%.*s' did not receive an i1 operand in the backend",
                  (int)e->name.len, e->name.data);
        return NULL;
    }

    LLVMBasicBlockRef lhs_block = LLVMGetInsertBlock(g->b);
    if (!lhs_block || LLVMGetBasicBlockTerminator(lhs_block)) return NULL;
    LLVMBasicBlockRef rhs_block = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn,
                                                                  is_and ? "and.rhs" : "or.rhs");
    LLVMBasicBlockRef short_block = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn,
                                                                    is_and ? "and.short" : "or.short");
    LLVMBasicBlockRef merge_block = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn,
                                                                    is_and ? "and.end" : "or.end");

    /* AND evaluates the RHS only after true; OR evaluates it only after false. */
    LLVMBuildCondBr(g->b, lhs,
                    is_and ? rhs_block : short_block,
                    is_and ? short_block : rhs_block);

    LLVMPositionBuilderAtEnd(g->b, short_block);
    LLVMValueRef shortcut = LLVMConstInt(i1, is_and ? 0 : 1, false);
    LLVMBuildBr(g->b, merge_block);

    LLVMPositionBuilderAtEnd(g->b, rhs_block);
    LLVMValueRef rhs = grove_llvm_emit_expr(g, e->b);
    if (!rhs) return NULL;
    if (LLVMTypeOf(rhs) != i1) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E503", e->span,
                  "logical operands must lower to Bool values",
                  "logical operator '%.*s' did not receive an i1 right operand in the backend",
                  (int)e->name.len, e->name.data);
        return NULL;
    }
    LLVMBasicBlockRef rhs_exit = LLVMGetInsertBlock(g->b);
    bool rhs_reaches_merge = rhs_exit && !LLVMGetBasicBlockTerminator(rhs_exit);
    if (rhs_reaches_merge) LLVMBuildBr(g->b, merge_block);

    LLVMPositionBuilderAtEnd(g->b, merge_block);
    LLVMValueRef result = LLVMBuildPhi(g->b, i1, is_and ? "andtmp" : "ortmp");
    LLVMAddIncoming(result, &shortcut, &short_block, 1);
    if (rhs_reaches_merge) LLVMAddIncoming(result, &rhs, &rhs_exit, 1);
    return result;
}

LLVMValueRef grove_llvm_emit_binary(Gen *g, GroveAst *e) {
    if (e->c && e->c->kind == AST_FUNCTION && grove_llvm_is_operator_method_name_backend(e->name)) {
        LLVMValueRef mv = grove_llvm_emit_operator_method_binary(g, e);
        if (mv) return mv;
    }

    GroveType *at = grove_llvm_subst_type_current(g, grove_llvm_expr_type(g, e->a));
    GroveType *bt = grove_llvm_subst_type_current(g, grove_llvm_expr_type(g, e->b));
    bool unsigned_int_op = (grove_llvm_type_is_unsigned_integer(at) || grove_llvm_type_is_unsigned_integer(bt));
    bool cmp = grove_str_eq_c(e->name, "==") || grove_str_eq_c(e->name, "!=") || grove_str_eq_c(e->name, "<") || grove_str_eq_c(e->name, "<=") || grove_str_eq_c(e->name, ">") || grove_str_eq_c(e->name, ">=");
    bool logic = grove_str_eq_c(e->name, "and") || grove_str_eq_c(e->name, "or");
    bool numeric_builtin = at && bt && grove_llvm_type_is_numeric(at) && grove_llvm_type_is_numeric(bt);
    bool pointer_offset =
        ((grove_str_eq_c(e->name, "+") || grove_str_eq_c(e->name, "-")) &&
         at && at->kind == TYPE_POINTER && grove_llvm_type_is_integer(bt)) ||
        (grove_str_eq_c(e->name, "+") && bt && bt->kind == TYPE_POINTER &&
         grove_llvm_type_is_integer(at));
    bool bool_builtin = at && bt && at->kind == TYPE_BOOL && bt->kind == TYPE_BOOL && (cmp || logic);
    bool slice_equality = at && bt && grove_llvm_type_is_slice_equality_pair(at, bt) &&
                          (grove_str_eq_c(e->name, "==") || grove_str_eq_c(e->name, "!="));
    if (pointer_offset) {
        GroveAst *ptr_expr = at && at->kind == TYPE_POINTER ? e->a : e->b;
        GroveAst *off_expr = ptr_expr == e->a ? e->b : e->a;
        GroveType *ptr_ty = at && at->kind == TYPE_POINTER ? at : bt;
        GroveType *off_ty = ptr_expr == e->a ? bt : at;
        LLVMValueRef ptr = grove_llvm_emit_expr_expected(g, ptr_expr, ptr_ty);
        LLVMValueRef off = grove_llvm_emit_expr(g, off_expr);
        if (!ptr || !off || !ptr_ty || !ptr_ty->elem) return NULL;
        LLVMTypeRef index_ty = LLVMInt64TypeInContext(g->ctx);
        GroveType *usize_ty = grove_type(g->c, TYPE_USIZE, e->span);
        off = grove_llvm_numeric_cast_typed(g, off, off_ty, index_ty, usize_ty, "ptr.offset");
        if (!off) return NULL;
        if (grove_str_eq_c(e->name, "-"))
            off = LLVMBuildSub(g->b, LLVMConstInt(index_ty, 0, false), off, "ptr.neg_offset");
        LLVMValueRef indices[1] = { off };
        return LLVMBuildInBoundsGEP2(g->b, grove_llvm_llvm_type(g, ptr_ty->elem),
                                     ptr, indices, 1, "ptr.offset");
    }
    if (slice_equality) {
        LLVMValueRef av = grove_llvm_emit_expr_expected(g, e->a, at);
        LLVMValueRef bv = grove_llvm_emit_expr_expected(g, e->b, bt);
        if (!av || !bv) return NULL;
        return grove_llvm_emit_slice_equality(g, av, bv, at, grove_str_eq_c(e->name, "!="), e->span);
    }
    if ((grove_str_eq_c(e->name, "==") || grove_str_eq_c(e->name, "!=")) &&
        grove_llvm_fieldless_enum_equality(g, at, bt)) {
        LLVMValueRef av = grove_llvm_emit_expr_expected(g, e->a, at);
        LLVMValueRef bv = grove_llvm_emit_expr_expected(g, e->b, bt);
        if (!av || !bv) return NULL;
        LLVMValueRef atag = LLVMBuildExtractValue(g->b, av, 0, "enum.eq.left");
        LLVMValueRef btag = LLVMBuildExtractValue(g->b, bv, 0, "enum.eq.right");
        return LLVMBuildICmp(g->b, grove_str_eq_c(e->name, "==") ? LLVMIntEQ : LLVMIntNE,
                            atag, btag, grove_str_eq_c(e->name, "==") ? "enum.eq" : "enum.ne");
    }
    if (logic && bool_builtin) return grove_llvm_emit_logical_short_circuit(g, e);
    if (!numeric_builtin && !bool_builtin && grove_llvm_is_operator_method_name_backend(e->name)) {
        LLVMValueRef mv = grove_llvm_emit_operator_method_binary(g, e);
        if (mv) return mv;
        GroveStr an = grove_llvm_backend_type_display(g, at);
        GroveStr bn = grove_llvm_backend_type_display(g, bt);
        grove_diag(g->c, GROVE_DIAG_ERROR, "E231", e->span,
                  "define a compatible operator method on the left-hand type or convert the operands explicitly",
                  "operator '%.*s' is not defined for types %.*s and %.*s",
                  (int)e->name.len, e->name.data,
                  (int)an.len, an.data ? an.data : "?",
                  (int)bn.len, bn.data ? bn.data : "?");
        return NULL;
    }

    LLVMValueRef a = grove_llvm_emit_expr(g, e->a);
    LLVMValueRef b = grove_llvm_emit_expr(g, e->b);
    if (!a || !b) return NULL;
    LLVMTypeRef dst = grove_llvm_wider_numeric_type(g, LLVMTypeOf(a), LLVMTypeOf(b));
    a = grove_llvm_numeric_cast_typed(g, a, at, dst, at, "numlhs");
    b = grove_llvm_numeric_cast_typed(g, b, bt, dst, bt, "numrhs");
    if (!a || !b) return NULL;
    bool fp = grove_llvm_llvm_is_float(LLVMTypeOf(a));
    if (grove_str_eq_c(e->name, "+")) return fp ? LLVMBuildFAdd(g->b, a, b, "faddtmp") : LLVMBuildAdd(g->b, a, b, "addtmp");
    if (grove_str_eq_c(e->name, "-")) return fp ? LLVMBuildFSub(g->b, a, b, "fsubtmp") : LLVMBuildSub(g->b, a, b, "subtmp");
    if (grove_str_eq_c(e->name, "*")) return fp ? LLVMBuildFMul(g->b, a, b, "fmultmp") : LLVMBuildMul(g->b, a, b, "multmp");
    if (grove_str_eq_c(e->name, "/")) return fp ? LLVMBuildFDiv(g->b, a, b, "fdivtmp") : (unsigned_int_op ? LLVMBuildUDiv(g->b, a, b, "udivtmp") : LLVMBuildSDiv(g->b, a, b, "divtmp"));
    if (grove_str_eq_c(e->name, "%")) return fp ? LLVMBuildFRem(g->b, a, b, "fmodtmp") : (unsigned_int_op ? LLVMBuildURem(g->b, a, b, "umodtmp") : LLVMBuildSRem(g->b, a, b, "modtmp"));
    if (grove_str_eq_c(e->name, "^")) return LLVMBuildXor(g->b, a, b, "xortmp");
    if (grove_str_eq_c(e->name, "&")) return LLVMBuildAnd(g->b, a, b, "bandtmp");
    if (grove_str_eq_c(e->name, "<<")) return LLVMBuildShl(g->b, a, b, "shltmp");
    if (grove_str_eq_c(e->name, ">>")) return unsigned_int_op ? LLVMBuildLShr(g->b, a, b, "lshrtmp") : LLVMBuildAShr(g->b, a, b, "shrtmp");
    if (grove_str_eq_c(e->name, "|")) return LLVMBuildOr(g->b, a, b, "bortmp");
    if (grove_str_eq_c(e->name, "==")) return fp ? LLVMBuildFCmp(g->b, LLVMRealOEQ, a, b, "feqtmp") : LLVMBuildICmp(g->b, LLVMIntEQ, a, b, "eqtmp");
    if (grove_str_eq_c(e->name, "!=")) return fp ? LLVMBuildFCmp(g->b, LLVMRealONE, a, b, "fnetmp") : LLVMBuildICmp(g->b, LLVMIntNE, a, b, "netmp");
    if (grove_str_eq_c(e->name, "<")) return fp ? LLVMBuildFCmp(g->b, LLVMRealOLT, a, b, "flttmp") : LLVMBuildICmp(g->b, unsigned_int_op ? LLVMIntULT : LLVMIntSLT, a, b, unsigned_int_op ? "ulttmp" : "lttmp");
    if (grove_str_eq_c(e->name, "<=")) return fp ? LLVMBuildFCmp(g->b, LLVMRealOLE, a, b, "fletmp") : LLVMBuildICmp(g->b, unsigned_int_op ? LLVMIntULE : LLVMIntSLE, a, b, unsigned_int_op ? "uletmp" : "letmp");
    if (grove_str_eq_c(e->name, ">")) return fp ? LLVMBuildFCmp(g->b, LLVMRealOGT, a, b, "fgttmp") : LLVMBuildICmp(g->b, unsigned_int_op ? LLVMIntUGT : LLVMIntSGT, a, b, unsigned_int_op ? "ugttmp" : "gttmp");
    if (grove_str_eq_c(e->name, ">=")) return fp ? LLVMBuildFCmp(g->b, LLVMRealOGE, a, b, "fgetmp") : LLVMBuildICmp(g->b, unsigned_int_op ? LLVMIntUGE : LLVMIntSGE, a, b, unsigned_int_op ? "ugetmp" : "getmp");
    if (grove_str_eq_c(e->name, "and")) return LLVMBuildAnd(g->b, a, b, "andtmp");
    if (grove_str_eq_c(e->name, "or")) return LLVMBuildOr(g->b, a, b, "ortmp");
    grove_diag(g->c, GROVE_DIAG_ERROR, "E503", e->span, "operator is not valid for this expression", "invalid binary operator '%.*s'", (int)e->name.len, e->name.data);
    return NULL;
}

LLVMValueRef grove_llvm_declare_libc(Gen *g, const char *name, LLVMTypeRef ret, LLVMTypeRef *args, unsigned argc) {
    LLVMValueRef f = LLVMGetNamedFunction(g->mod, name);
    if (f) return f;
    LLVMTypeRef ft = LLVMFunctionType(ret, args, argc, false);
    f = LLVMAddFunction(g->mod, name, ft);
    LLVMSetLinkage(f, LLVMExternalLinkage);
    return f;
}

LLVMValueRef grove_llvm_emit_memory_intrinsic_call(Gen *g, GroveStr intr, GroveAst *call) {
    LLVMTypeRef ptr = LLVMPointerTypeInContext(g->ctx, 0);
    LLVMTypeRef usize = LLVMInt64TypeInContext(g->ctx);
    LLVMTypeRef i32 = LLVMInt32TypeInContext(g->ctx);
    const char *cname = NULL;
    LLVMTypeRef ret = ptr;
    LLVMTypeRef tys[3] = {0};
    unsigned argc = (unsigned)call->children.len;
    unsigned want = 0;
    if (grove_str_eq_c(intr, "grove.mem.malloc")) { cname = "malloc"; tys[0] = usize; ret = ptr; want = 1; }
    else if (grove_str_eq_c(intr, "grove.mem.free")) { cname = "free"; tys[0] = ptr; ret = LLVMVoidTypeInContext(g->ctx); want = 1; }
    else if (grove_str_eq_c(intr, "grove.mem.realloc")) { cname = "realloc"; tys[0] = ptr; tys[1] = usize; ret = ptr; want = 2; }
    else if (grove_str_eq_c(intr, "grove.mem.memcpy")) { cname = "memcpy"; tys[0] = ptr; tys[1] = ptr; tys[2] = usize; ret = ptr; want = 3; }
    else if (grove_str_eq_c(intr, "grove.mem.memmove")) { cname = "memmove"; tys[0] = ptr; tys[1] = ptr; tys[2] = usize; ret = ptr; want = 3; }
    else if (grove_str_eq_c(intr, "grove.mem.memset")) { cname = "memset"; tys[0] = ptr; tys[1] = i32; tys[2] = usize; ret = ptr; want = 3; }
    else if (grove_str_eq_c(intr, "grove.mem.memcmp")) { cname = "memcmp"; tys[0] = ptr; tys[1] = ptr; tys[2] = usize; ret = i32; want = 3; }
    else return NULL;
    if (argc != want) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E504", call->span, "memory intrinsic arity must match its declaration", "wrong memory intrinsic arity");
        return NULL;
    }
    LLVMValueRef vals[3] = {0};
    for (unsigned i = 0; i < argc; ++i) {
        LLVMValueRef raw = grove_llvm_emit_expr(g, call->children.items[i]);
        vals[i] = grove_llvm_cast_value(g, raw, tys[i], "memarg");
        if (!vals[i]) return NULL;
    }
    LLVMValueRef f = grove_llvm_declare_libc(g, cname, ret, tys, want);
    return LLVMBuildCall2(g->b, LLVMGlobalGetValueType(f), f, vals, argc, LLVMGetTypeKind(ret) == LLVMVoidTypeKind ? "" : "memcall");
}


typedef struct GroveTypeText {
    char *data;
    size_t len;
    size_t cap;
} GroveTypeText;

static bool grove_llvm_type_text_reserve(GroveTypeText *out, size_t extra) {
    if (!out) return false;
    size_t need = out->len + extra + 1;
    if (need <= out->cap) return true;
    size_t cap = out->cap ? out->cap : 64;
    while (cap < need) cap *= 2;
    char *next = realloc(out->data, cap);
    if (!next) return false;
    out->data = next;
    out->cap = cap;
    return true;
}

static bool grove_llvm_type_text_push_n(GroveTypeText *out, const char *text, size_t len) {
    if (!grove_llvm_type_text_reserve(out, len)) return false;
    if (len) memcpy(out->data + out->len, text, len);
    out->len += len;
    out->data[out->len] = '\0';
    return true;
}

static bool grove_llvm_type_text_push(GroveTypeText *out, const char *text) {
    return grove_llvm_type_text_push_n(out, text, text ? strlen(text) : 0);
}

static bool grove_llvm_type_text_push_u64(GroveTypeText *out, uint64_t value) {
    char buf[32];
    int n = snprintf(buf, sizeof(buf), "%llu", (unsigned long long)value);
    return n >= 0 && grove_llvm_type_text_push_n(out, buf, (size_t)n);
}

static GroveAst *grove_llvm_type_metadata_decl(Gen *g, GroveType *type) {
    if (!g || !type) return NULL;
    if (type->decl) return type->decl;
    if (type->kind == TYPE_NAMED || type->kind == TYPE_GENERIC)
        return grove_llvm_find_type_decl_backend(g, type->name);
    return NULL;
}

static GroveAst *grove_llvm_type_metadata_module(Gen *g, GroveAst *decl) {
    if (!g || !decl) return NULL;
    for (size_t mi = 0; mi < g->c->modules.len; ++mi) {
        GroveAst *module = g->c->modules.items[mi];
        for (size_t i = 0; module && i < module->children.len; ++i)
            if (module->children.items[i] == decl) return module;
    }
    return NULL;
}

static bool grove_llvm_type_metadata_path_inside(const char *path, const char *root,
                                                  const char **relative_out) {
    if (!path || !root || !*root) return false;
    size_t n = strlen(root);
    if (strncmp(path, root, n) != 0 || (path[n] != '/' && path[n] != '\0')) return false;
    const char *relative = path + n;
    if (*relative == '/') relative++;
    if (relative_out) *relative_out = relative;
    return true;
}

static bool grove_llvm_type_text_push_module_path(Gen *g, GroveTypeText *out, GroveAst *module) {
    const char *path = module && module->name.data ? module->name.data : NULL;
    const char *relative = path;
    const char *prefix = "external";
    if (path && grove_llvm_type_metadata_path_inside(path, g->c->cfg.std_path, &relative)) {
        prefix = "std";
    } else if (path && grove_llvm_type_metadata_path_inside(path, g->c->cfg.core_path, &relative)) {
        prefix = "core";
    } else if (path && grove_llvm_type_metadata_path_inside(path, g->c->cfg.module_root, &relative)) {
        prefix = "root";
    }
    if (!grove_llvm_type_text_push(out, prefix)) return false;
    if (!relative || !*relative) return true;
    if (!grove_llvm_type_text_push(out, "::")) return false;
    size_t n = strlen(relative);
    if (n >= 3 && strcmp(relative + n - 3, ".gv") == 0) n -= 3;
    for (size_t i = 0; i < n; ++i) {
        if (relative[i] == '/' || relative[i] == ':') {
            if (!grove_llvm_type_text_push(out, "::")) return false;
        } else if (!grove_llvm_type_text_push_n(out, relative + i, 1)) return false;
    }
    return true;
}

static const char *grove_llvm_type_primitive_name(GroveTypeKind kind) {
    switch (kind) {
        case TYPE_UNIT: return "()";
        case TYPE_BOOL: return "Bool";
        case TYPE_I8: return "I8"; case TYPE_I16: return "I16"; case TYPE_I32: return "I32";
        case TYPE_I64: return "I64"; case TYPE_I128: return "I128";
        case TYPE_U8: return "U8"; case TYPE_U16: return "U16"; case TYPE_U32: return "U32";
        case TYPE_U64: return "U64"; case TYPE_U128: return "U128"; case TYPE_USIZE: return "USize";
        case TYPE_F8: return "F8"; case TYPE_F16: return "F16"; case TYPE_F32: return "F32";
        case TYPE_F64: return "F64"; case TYPE_F128: return "F128";
        default: return NULL;
    }
}

static bool grove_llvm_type_text_append(Gen *g, GroveTypeText *out, GroveType *type) {
    if (!type) return grove_llvm_type_text_push(out, "<invalid>");
    const char *primitive = grove_llvm_type_primitive_name(type->kind);
    if (primitive) return grove_llvm_type_text_push(out, primitive);
    switch (type->kind) {
        case TYPE_POINTER:
            return grove_llvm_type_text_push(out, "*") && grove_llvm_type_text_append(g, out, type->elem);
        case TYPE_SLICE:
            return grove_llvm_type_text_push(out, "[]") && grove_llvm_type_text_append(g, out, type->elem);
        case TYPE_ARRAY:
            return grove_llvm_type_text_push(out, "[") && grove_llvm_type_text_append(g, out, type->elem) &&
                   grove_llvm_type_text_push(out, "; ") && grove_llvm_type_text_push_u64(out, type->length) &&
                   grove_llvm_type_text_push(out, "]");
        case TYPE_TUPLE:
            if (!grove_llvm_type_text_push(out, "(")) return false;
            for (size_t i = 0; i < type->args.len; ++i) {
                if (i && !grove_llvm_type_text_push(out, ", ")) return false;
                if (!grove_llvm_type_text_append(g, out, type->args.items[i])) return false;
            }
            if (type->args.len == 1 && !grove_llvm_type_text_push(out, ",")) return false;
            return grove_llvm_type_text_push(out, ")");
        case TYPE_FUNCTION:
            if (!grove_llvm_type_text_push(out, "fun(")) return false;
            for (size_t i = 0; i < type->args.len; ++i) {
                if (i && !grove_llvm_type_text_push(out, ", ")) return false;
                if (!grove_llvm_type_text_append(g, out, type->args.items[i])) return false;
            }
            return grove_llvm_type_text_push(out, ")-> ") && grove_llvm_type_text_append(g, out, type->elem);
        case TYPE_NAMED:
        case TYPE_GENERIC: {
            GroveAst *decl = grove_llvm_type_metadata_decl(g, type);
            GroveAst *module = grove_llvm_type_metadata_module(g, decl);
            if (module && module->name.data && module->name.len) {
                if (!grove_llvm_type_text_push_module_path(g, out, module) ||
                    !grove_llvm_type_text_push(out, "::")) return false;
            }
            if (!grove_llvm_type_text_push_n(out, type->name.data ? type->name.data : "?", type->name.data ? type->name.len : 1)) return false;
            if (!type->args.len) return true;
            if (!grove_llvm_type_text_push(out, "<")) return false;
            for (size_t i = 0; i < type->args.len; ++i) {
                if (i && !grove_llvm_type_text_push(out, ", ")) return false;
                if (!grove_llvm_type_text_append(g, out, type->args.items[i])) return false;
            }
            return grove_llvm_type_text_push(out, ">");
        }
        default:
            return grove_llvm_type_text_push(out, "<invalid>");
    }
}

static uint64_t grove_llvm_type_hash(const char *text, size_t len, uint64_t seed) {
    uint64_t hash = seed;
    for (size_t i = 0; i < len; ++i) {
        hash ^= (unsigned char)text[i];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

static GroveType *grove_llvm_type_intrinsic_subject(Gen *g, GroveAst *call, FnSym *fn) {
    GroveType *actual = fn ? fn->actual : NULL;
    if (!actual && call) actual = call->call_actual;
    actual = grove_llvm_subst_type_current(g, actual);
    if (!actual || actual->args.len != 1) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E541", call ? call->span : (GroveSpan){0},
                  "type metadata intrinsics require one concrete type argument",
                  "invalid concrete generic metadata instance");
        return NULL;
    }
    return grove_llvm_subst_type_current(g, actual->args.items[0]);
}

static LLVMValueRef grove_llvm_emit_type_intrinsic_call(Gen *g, GroveStr intr, GroveAst *call, FnSym *fn) {
    if (!grove_str_eq_c(intr, "grove.type.id") && !grove_str_eq_c(intr, "grove.type.name") &&
        !grove_str_eq_c(intr, "grove.type.size")) return NULL;
    if (!call || call->children.len != 0) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E504", call ? call->span : (GroveSpan){0},
                  "type metadata intrinsics take no value arguments",
                  "wrong type metadata intrinsic arity");
        return NULL;
    }
    GroveType *subject = grove_llvm_type_intrinsic_subject(g, call, fn);
    if (!subject) return NULL;
    if (grove_str_eq_c(intr, "grove.type.size")) {
        LLVMValueRef value = LLVMSizeOf(grove_llvm_llvm_type(g, subject));
        GroveType *result = grove_llvm_subst_type_current(g, call->type);
        return grove_llvm_cast_value_typed(g, value, grove_type(g->c, TYPE_USIZE, call->span),
                                           grove_llvm_llvm_type(g, result), result, "type.size");
    }

    GroveTypeText text = {0};
    if (!grove_llvm_type_text_append(g, &text, subject)) {
        free(text.data);
        grove_diag(g->c, GROVE_DIAG_ERROR, "E542", call->span,
                  "type metadata name allocation failed", "cannot materialize type metadata name");
        return NULL;
    }
    if (grove_str_eq_c(intr, "grove.type.id")) {
        uint64_t words[2] = {
            grove_llvm_type_hash(text.data, text.len, UINT64_C(1469598103934665603)),
            grove_llvm_type_hash(text.data, text.len, UINT64_C(1099511628211) ^ UINT64_C(0x9e3779b97f4a7c15))
        };
        free(text.data);
        return LLVMConstIntOfArbitraryPrecision(LLVMInt128TypeInContext(g->ctx), 2, words);
    }

    GroveAst literal = {0};
    literal.kind = AST_STRING;
    literal.span = call->span;
    literal.name = (GroveStr){ text.data, text.len };
    GroveType *result = grove_llvm_subst_type_current(g, call->type);
    LLVMValueRef value = grove_llvm_emit_string_as(g, &literal, result);
    free(text.data);
    return value;
}

LLVMValueRef grove_llvm_emit_intrinsic_call(Gen *g, GroveStr intr, GroveAst *call, FnSym *fn) {
    LLVMValueRef type = grove_llvm_emit_type_intrinsic_call(g, intr, call, fn);
    if (type) return type;
    LLVMValueRef mem = grove_llvm_emit_memory_intrinsic_call(g, intr, call);
    if (mem) return mem;
    unsigned argc = (unsigned)call->children.len;
    LLVMTypeRef i64 = LLVMInt64TypeInContext(g->ctx);
    LLVMTypeRef argtys[7] = {0};
    LLVMValueRef args[7] = {0};
    for (unsigned i = 0; i < argc && i < 7; ++i) {
        argtys[i] = i64;
        LLVMValueRef raw = grove_llvm_emit_expr(g, call->children.items[i]);
        args[i] = grove_llvm_cast_value(g, raw, i64, "sysarg");
        if (!args[i]) return NULL;
    }
    const char *constraints[] = {
        "={rax},{rax},~{rcx},~{r11},~{memory}",
        "={rax},{rax},{rdi},~{rcx},~{r11},~{memory}",
        "={rax},{rax},{rdi},{rsi},~{rcx},~{r11},~{memory}",
        "={rax},{rax},{rdi},{rsi},{rdx},~{rcx},~{r11},~{memory}",
        "={rax},{rax},{rdi},{rsi},{rdx},{r10},~{rcx},~{r11},~{memory}",
        "={rax},{rax},{rdi},{rsi},{rdx},{r10},{r8},~{rcx},~{r11},~{memory}",
        "={rax},{rax},{rdi},{rsi},{rdx},{r10},{r8},{r9},~{rcx},~{r11},~{memory}"
    };
    unsigned n = 99;
    for (unsigned i = 0; i <= 6; ++i) {
        char expected[32];
        snprintf(expected, sizeof(expected), "grove.syscall%u", i);
        if (grove_str_eq_c(intr, expected)) { n = i; break; }
    }
    if (n == 99 || argc != n + 1) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E504", call->span, "syscall intrinsic takes syscall number plus its arguments", "wrong syscall intrinsic arity");
        return NULL;
    }
    LLVMTypeRef fty = LLVMFunctionType(i64, argtys, argc, false);
    LLVMValueRef ia = LLVMGetInlineAsm(fty, "syscall", strlen("syscall"), constraints[n], strlen(constraints[n]), true, false, LLVMInlineAsmDialectATT, false);
    return LLVMBuildCall2(g->b, fty, ia, args, argc, "syscall");
}


/* Structural aggregate recursion is intentionally method-name driven rather
   than trait-name driven. The core library declares the implementation with
   `@intrinsic("grove.aggregate.recurse")`; for every field the backend selects
   and invokes that same method through the normal trait registry. */
static LLVMValueRef grove_llvm_aggregate_sink_byte(Gen *g, LLVMValueRef sink,
                                                    GroveType *sink_ty, unsigned char byte) {
    if (!sink || !sink_ty || sink_ty->kind != TYPE_FUNCTION || sink_ty->args.len != 1) return NULL;
    LLVMTypeRef i8 = LLVMInt8TypeInContext(g->ctx);
    LLVMValueRef storage = LLVMBuildAlloca(g->b, i8, "aggregate.byte");
    LLVMBuildStore(g->b, LLVMConstInt(i8, byte, false), storage);
    GroveType *u8 = grove_type(g->c, TYPE_U8, (GroveSpan){0});
    GroveType *slice = grove_type(g->c, TYPE_SLICE, (GroveSpan){0});
    slice->elem = u8;
    LLVMValueRef text = LLVMGetUndef(grove_llvm_llvm_type(g, slice));
    text = LLVMBuildInsertValue(g->b, text, storage, 0, "aggregate.ptr");
    text = LLVMBuildInsertValue(g->b, text,
                                LLVMConstInt(LLVMInt64TypeInContext(g->ctx), 1, false),
                                1, "aggregate.len");
    LLVMValueRef env = LLVMBuildExtractValue(g->b, sink, 0, "aggregate.env");
    LLVMValueRef fn = LLVMBuildExtractValue(g->b, sink, 1, "aggregate.sink");
    LLVMTypeRef fn_ty = grove_llvm_unit_call_type(g, sink_ty);
    LLVMValueRef args[2] = { env, text };
    return LLVMBuildCall2(g->b, fn_ty, fn, args, 2, "");
}

static LLVMValueRef grove_llvm_aggregate_emit_value(Gen *g, GroveAst *owner,
                                                     GroveStr method_name,
                                                     LLVMValueRef aggregate,
                                                     GroveType *aggregate_ty,
                                                     LLVMValueRef sink,
                                                     GroveType *sink_ty);

static LLVMValueRef grove_llvm_aggregate_dispatch_field(Gen *g, GroveAst *owner,
                                                         GroveStr method_name,
                                                         LLVMValueRef value,
                                                         GroveType *field_ty,
                                                         LLVMValueRef sink,
                                                         GroveType *sink_ty) {
    GroveAst *target = grove_llvm_select_concrete_trait_method(g, owner, field_ty, method_name);
    if (!target) {
        GroveStr display = grove_llvm_backend_type_display(g, field_ty);
        grove_diag(g->c, GROVE_DIAG_ERROR, "E539", owner->span,
                   "implement the aggregate method for every element type",
                   "no implementation of '%.*s' for aggregate element type '%.*s'",
                   (int)method_name.len, method_name.data, (int)display.len, display.data);
        return NULL;
    }
    GroveStr intr = {0};
    if (grove_llvm_has_attr_intrinsic(target, &intr) && grove_str_eq_c(intr, "grove.aggregate.recurse"))
        return grove_llvm_aggregate_emit_value(g, target, method_name, value, field_ty, sink, sink_ty);

    /* Build only the semantic shape needed for generic specialization. The
       value itself is already materialized and is passed directly below. */
    GroveAst receiver = {0}; receiver.kind = AST_NAME; receiver.type = field_ty;
    GroveAst access = {0}; access.kind = AST_FIELD_ACCESS; access.a = &receiver; access.name = method_name;
    GroveAst fake = {0}; fake.kind = AST_CALL; fake.a = &access; fake.c = target;
    GroveAst sink_expr = {0}; sink_expr.kind = AST_NAME; sink_expr.type = sink_ty;
    grove_vec_push(&fake.children, &sink_expr);
    GroveType *actual = grove_llvm_call_specialization_actual(g, &fake, target);
    LLVMValueRef fn = grove_llvm_declare_function_actual(g, target, actual);
    free(fake.children.items);
    if (!fn) return NULL;
    LLVMTypeRef fn_ty = LLVMGlobalGetValueType(fn);
    unsigned argc = LLVMCountParamTypes(fn_ty);
    if (argc != 2) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E540", owner->span,
                   "an aggregate dispatch target must accept its element receiver and sink",
                   "aggregate method '%.*s' materialized with %u ABI parameters instead of 2",
                   (int)method_name.len, method_name.data, argc);
        return NULL;
    }

    /* `self` is a by-reference ABI parameter even when it is immutable.
       Ordinary call lowering gets the receiver expression and can create the
       readonly temporary there. Aggregate recursion already owns a materialized
       field value, so it must reproduce that ABI adaptation explicitly instead
       of passing the extracted value straight into the call. */
    GroveAst *receiver_param = grove_llvm_function_value_param_at(target, 0);
    GroveType *receiver_ty = grove_llvm_param_concrete_type(g, target, actual, receiver_param);
    LLVMTypeRef receiver_value_ty = grove_llvm_llvm_type(g, receiver_ty);
    LLVMValueRef receiver_value = value;
    if (receiver_value && LLVMTypeOf(receiver_value) != receiver_value_ty) {
        receiver_value = grove_llvm_numeric_cast_typed(g, receiver_value, field_ty,
                                                        receiver_value_ty, receiver_ty,
                                                        "aggregate.receiver.cast");
    }
    if (!receiver_value || LLVMTypeOf(receiver_value) != receiver_value_ty) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E541", owner->span,
                   "the aggregate element type must match the selected method receiver",
                   "aggregate field cannot be adapted to '%.*s' before backend dispatch",
                   (int)method_name.len, method_name.data);
        return NULL;
    }

    LLVMValueRef args[2] = { receiver_value, sink };
    if (receiver_param && receiver_param->flag) {
        LLVMValueRef slot = LLVMBuildAlloca(g->b, receiver_value_ty, "aggregate.receiver.tmp");
        LLVMBuildStore(g->b, receiver_value, slot);
        args[0] = slot;
    }
    return LLVMBuildCall2(g->b, fn_ty, fn, args, 2, "");
}

static LLVMValueRef grove_llvm_aggregate_emit_value(Gen *g, GroveAst *owner,
                                                     GroveStr method_name,
                                                     LLVMValueRef aggregate,
                                                     GroveType *aggregate_ty,
                                                     LLVMValueRef sink,
                                                     GroveType *sink_ty) {
    if (!aggregate_ty || !(aggregate_ty->kind == TYPE_TUPLE || aggregate_ty->kind == TYPE_ARRAY)) return NULL;
    LLVMValueRef out = grove_llvm_aggregate_sink_byte(g, sink, sink_ty,
        aggregate_ty->kind == TYPE_TUPLE ? '(' : '[');
    size_t fields = aggregate_ty->kind == TYPE_TUPLE ? aggregate_ty->args.len : (size_t)aggregate_ty->length;
    for (size_t i = 0; i < fields; ++i) {
        if (i) out = grove_llvm_aggregate_sink_byte(g, sink, sink_ty, ',');
        if (i) out = grove_llvm_aggregate_sink_byte(g, sink, sink_ty, ' ');
        GroveType *field_ty = aggregate_ty->kind == TYPE_TUPLE ? aggregate_ty->args.items[i] : aggregate_ty->elem;
        LLVMValueRef field = LLVMBuildExtractValue(g->b, aggregate, (unsigned)i, "aggregate.field");
        out = grove_llvm_aggregate_dispatch_field(g, owner, method_name, field, field_ty, sink, sink_ty);
        if (!out) return NULL;
    }
    return grove_llvm_aggregate_sink_byte(g, sink, sink_ty,
        aggregate_ty->kind == TYPE_TUPLE ? ')' : ']');
}

LLVMValueRef grove_llvm_emit_aggregate_recurse(Gen *g, GroveAst *call, GroveAst *method) {
    if (!g || !call || !method || !call->a || call->a->kind != AST_FIELD_ACCESS || call->children.len != 1) return NULL;
    GroveType *aggregate_ty = grove_llvm_subst_type_current(g, grove_llvm_expr_type(g, call->a->a));
    GroveType *sink_ty = grove_llvm_subst_type_current(g, grove_llvm_expr_type(g, call->children.items[0]));
    LLVMValueRef aggregate = grove_llvm_emit_expr(g, call->a->a);
    LLVMValueRef sink = grove_llvm_emit_expr(g, call->children.items[0]);
    if (!aggregate || !sink) return NULL;
    return grove_llvm_aggregate_emit_value(g, method, method->name, aggregate, aggregate_ty, sink, sink_ty);
}

LLVMValueRef grove_llvm_emit_struct_literal(Gen *g, GroveAst *e) {
    GroveType *bt = grove_llvm_subst_type_current(g, e->type);
    if (!bt) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E515", e->span, "literal must carry a concrete type", "anonymous literal reached backend");
        return NULL;
    }
    LLVMTypeRef ty = grove_llvm_llvm_type(g, bt);
    LLVMValueRef out = LLVMGetUndef(ty);

    if (bt->kind == TYPE_SLICE) {
        GroveAst *ptr_init = NULL;
        GroveAst *len_init = NULL;
        for (size_t i = 0; i < e->children.len; ++i) {
            GroveAst *f = e->children.items[i];
            if (!f || f->kind != AST_FIELD) continue;
            if (grove_str_eq_c(f->name, "ptr")) ptr_init = f->a;
            else if (grove_str_eq_c(f->name, "len")) len_init = f->a;
        }
        if (!ptr_init || !len_init) {
            grove_diag(g->c, GROVE_DIAG_ERROR, "E516", e->span, "slice literals need ptr and len fields", "missing field in slice literal");
            return NULL;
        }
        GroveType *ptr_ty = grove_type(g->c, TYPE_POINTER, e->span);
        ptr_ty->elem = bt->elem;
        LLVMValueRef ptr = grove_llvm_emit_expr_expected(g, ptr_init, ptr_ty);
        LLVMValueRef len = grove_llvm_emit_expr_expected(g, len_init, grove_type(g->c, TYPE_USIZE, e->span));
        if (!ptr || !len) return NULL;
        out = LLVMBuildInsertValue(g->b, out, ptr, 0, "slice.ptr");
        out = LLVMBuildInsertValue(g->b, out, len, 1, "slice.len");
        return out;
    }

    if (bt->kind != TYPE_NAMED && bt->kind != TYPE_GENERIC) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E515", e->span, "struct literal must carry a concrete struct type", "anonymous struct literal reached backend");
        return NULL;
    }
    GroveAst *st = bt->decl ? bt->decl : grove_llvm_find_struct_decl(g, bt->name);
    if (!st) return NULL;
    unsigned idx = 0;
    for (size_t i = 0; i < st->children.len; ++i) {
        GroveAst *decl = st->children.items[i];
        if (decl->kind != AST_FIELD) continue;
        GroveAst *init = NULL;
        for (size_t j = 0; j < e->children.len; ++j) {
            GroveAst *f = e->children.items[j];
            if (f->kind == AST_FIELD && grove_str_eq(f->name, decl->name)) { init = f->a; break; }
        }
        if (!init) {
            grove_diag(g->c, GROVE_DIAG_ERROR, "E516", e->span, "initialize every field in the struct literal", "missing field '%.*s'", (int)decl->name.len, decl->name.data);
            return NULL;
        }
        GroveType *field_ty = grove_llvm_subst_type_for_decl(g, st, bt, decl->type);
        LLVMValueRef val = grove_llvm_emit_expr_expected(g, init, field_ty);
        if (!val) return NULL;
        out = LLVMBuildInsertValue(g->b, out, val, idx, "field");
        idx++;
    }
    return out;
}

bool grove_llvm_call_enum_parts_backend(Gen *g, GroveAst *e, GroveAst **out_en, GroveAst **out_variant, GroveType **out_base) {
    if (out_en) *out_en = NULL;
    if (out_variant) *out_variant = NULL;
    if (out_base) *out_base = NULL;
    if (!e || e->kind != AST_CALL || !e->a || e->a->kind != AST_STATIC_ACCESS) return false;
    GroveType *base_ty = grove_llvm_static_base_type_backend(g, e->a->a);
    GroveStr enum_name = grove_llvm_recv_name_from_static_base(e->a->a);
    if ((!enum_name.data || enum_name.len == 0) && base_ty) enum_name = base_ty->name;
    GroveAst *en = (base_ty && base_ty->decl && base_ty->decl->kind == AST_ENUM)
                    ? base_ty->decl : grove_llvm_find_enum_decl_backend(g, enum_name);
    if (!en) return false;
    GroveAst *variant = (e->c && e->c->kind == AST_VARIANT) ? e->c : grove_llvm_find_enum_variant_backend(g, en, e->a->name);
    if (!variant) return false;
    if (out_en) *out_en = en;
    if (out_variant) *out_variant = variant;
    if (out_base) *out_base = base_ty;
    return true;
}

LLVMValueRef grove_llvm_emit_enum_constructor_as(Gen *g, GroveAst *e, GroveType *expected) {
    GroveAst *en = NULL;
    GroveAst *variant = NULL;
    GroveType *base_ty = NULL;
    if (!grove_llvm_call_enum_parts_backend(g, e, &en, &variant, &base_ty)) return NULL;

    GroveType *actual = NULL;
    if (expected && (expected->kind == TYPE_NAMED || expected->kind == TYPE_GENERIC) && grove_str_eq(expected->name, en->name)) actual = expected;
    else if (e->type && (e->type->kind == TYPE_NAMED || e->type->kind == TYPE_GENERIC) && grove_str_eq(e->type->name, en->name)) actual = e->type;
    else if (base_ty && (base_ty->kind == TYPE_NAMED || base_ty->kind == TYPE_GENERIC) && grove_str_eq(base_ty->name, en->name)) actual = base_ty;
    if (!actual) {
        actual = grove_type(g->c, TYPE_NAMED, e->span);
        actual->name = en->name;
    }
    actual = grove_llvm_subst_type_current(g, actual);
    e->c = variant;
    e->type = actual;

    LLVMTypeRef ty = grove_llvm_llvm_type(g, actual);
    LLVMValueRef out = LLVMGetUndef(ty);
    unsigned tag = grove_llvm_enum_variant_index_backend(en, variant);
    out = LLVMBuildInsertValue(g->b, out, LLVMConstInt(LLVMInt32TypeInContext(g->ctx), tag, false), 0, "enum.tag");

    unsigned concrete_pi = 0;
    unsigned arg_i = 0;
    for (size_t i = 0; i < variant->children.len; ++i) {
        GroveAst *p = variant->children.items[i];
        if (!p || p->kind != AST_PARAM) continue;
        GroveType *want = grove_llvm_subst_type_for_decl(g, en, actual, p->type);
        if (grove_llvm_concrete_type_is_unit(want)) {
            continue;
        }
        if (arg_i >= e->children.len) {
            grove_diag(g->c, GROVE_DIAG_ERROR, "E531", e->span, "enum constructor needs the payload values required by the selected concrete variant", "missing enum payload for '%.*s'", (int)variant->name.len, variant->name.data);
            return NULL;
        }
        LLVMValueRef val = grove_llvm_emit_expr_expected(g, e->children.items[arg_i++], want);
        if (!val) return NULL;
        unsigned field = grove_llvm_enum_payload_field_offset_actual(g, en, actual, variant, concrete_pi++);
        out = LLVMBuildInsertValue(g->b, out, val, field, "enum.payload");
    }
    return out;
}

LLVMValueRef grove_llvm_emit_enum_constructor(Gen *g, GroveAst *e) {
    return grove_llvm_emit_enum_constructor_as(g, e, NULL);
}

LLVMValueRef grove_llvm_emit_c_vararg_expr(Gen *g, GroveAst *arg) {
    if (!arg) return NULL;
    if (arg->kind == AST_STRING) return grove_llvm_emit_string_as(g, arg, grove_llvm_make_pointer_u8(g, arg->span));

    LLVMValueRef v = grove_llvm_emit_expr(g, arg);
    if (!v) return NULL;

    GroveType *t = grove_llvm_expr_type(g, arg);
    if (t && t->kind == TYPE_BOOL)
        return grove_llvm_cast_value_typed(g, v, t, LLVMInt32TypeInContext(g->ctx), grove_type(g->c, TYPE_I32, arg->span), "vararg.bool");
    if (t && (t->kind == TYPE_I8 || t->kind == TYPE_U8 || t->kind == TYPE_I16 || t->kind == TYPE_U16))
        return grove_llvm_cast_value_typed(g, v, t, LLVMInt32TypeInContext(g->ctx), grove_type(g->c, TYPE_I32, arg->span), "vararg.intprom");
    if (t && t->kind == TYPE_F32)
        return grove_llvm_cast_value_typed(g, v, t, LLVMDoubleTypeInContext(g->ctx), grove_type(g->c, TYPE_F64, arg->span), "vararg.fprom");
    return v;
}
