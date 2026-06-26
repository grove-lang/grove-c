#include "llvm_internal.h"

GroveAst *grove_llvm_match_arm_variant(Gen *g, GroveType *match_ty, GroveAst *arm) {
    (void)match_ty;
    if (!arm || !arm->a) return NULL;
    GroveAst *pat = arm->a;
    if (pat->kind == AST_CALL && pat->a && pat->a->kind == AST_STATIC_ACCESS) {
        GroveStr ename = grove_llvm_recv_name_from_static_base(pat->a->a);
        GroveAst *en = grove_llvm_find_enum_decl_backend(g, ename);
        return grove_llvm_find_enum_variant_backend(g, en, pat->a->name);
    }
    return NULL;
}

bool grove_llvm_match_arm_is_wildcard(GroveAst *arm) {
    return arm && arm->a && arm->a->kind == AST_PATTERN_WILDCARD;
}

/* Build the full structural predicate for an enum-pattern tree before any
   bindings are introduced. The old emitter compared only the outer tag, then
   bound nested payload patterns unconditionally; `Result:Ok(Flow:Normal())`
   therefore also accepted `Result:Ok(Flow:Return(...))`. This routine is
   type-directed and recursively extracts the exact payload fields, so it is
   not coupled to Result, Option, or any library enum spelling. */

/* A payload pattern is either another enum pattern, a binding/wildcard, or an
   ordinary scalar expression such as `Option:Some(123)`. The latter used to
   fall through to `false`, so enum payload literal patterns never matched.
   Keep the comparison type-directed: it works for every scalar payload and
   does not know the name of any enum, library module, or literal value. */
static LLVMValueRef grove_llvm_emit_enum_payload_leaf_cond(Gen *g, GroveAst *pattern,
                                                            LLVMValueRef value,
                                                            GroveType *value_ty) {
    LLVMTypeRef i1 = LLVMInt1TypeInContext(g->ctx);
    if (!pattern || !value || !value_ty) return LLVMConstInt(i1, 0, false);
    value_ty = grove_llvm_subst_type_current(g, value_ty);
    if (!value_ty) return LLVMConstInt(i1, 0, false);
    if (pattern->kind == AST_PATTERN_WILDCARD || pattern->kind == AST_NAME)
        return LLVMConstInt(i1, 1, false);

    LLVMValueRef want = grove_llvm_emit_expr_expected(g, pattern, value_ty);
    if (!want) return LLVMConstInt(i1, 0, false);
    LLVMTypeRef value_llvm_ty = LLVMTypeOf(value);
    LLVMTypeRef want_llvm_ty = LLVMTypeOf(want);
    if (value_llvm_ty != want_llvm_ty) {
        want = grove_llvm_cast_value_typed(g, want, grove_llvm_expr_type(g, pattern),
                                            value_llvm_ty, value_ty,
                                            "match.payload.cast");
        if (!want) return LLVMConstInt(i1, 0, false);
    }
    if (grove_llvm_llvm_is_float(value_llvm_ty))
        return LLVMBuildFCmp(g->b, LLVMRealOEQ, value, want, "match.payload.eq");
    LLVMTypeKind kind = LLVMGetTypeKind(value_llvm_ty);
    if (kind == LLVMIntegerTypeKind || kind == LLVMPointerTypeKind)
        return LLVMBuildICmp(g->b, LLVMIntEQ, value, want, "match.payload.eq");

    grove_diag(g->c, GROVE_DIAG_ERROR, "E529", pattern->span,
               "use a binding, wildcard, nested enum pattern, or scalar literal here",
               "non-scalar enum payload pattern requires equality lowering");
    return LLVMConstInt(i1, 0, false);
}

static LLVMValueRef grove_llvm_emit_enum_pattern_cond(Gen *g, GroveAst *pattern,
                                                       LLVMValueRef value,
                                                       GroveType *value_ty) {
    LLVMTypeRef i1 = LLVMInt1TypeInContext(g->ctx);
    if (!pattern || !value_ty) return LLVMConstInt(i1, 0, false);
    value_ty = grove_llvm_subst_type_current(g, value_ty);
    if (!value_ty) return LLVMConstInt(i1, 0, false);
    if (pattern->kind == AST_PATTERN_WILDCARD || pattern->kind == AST_NAME)
        return LLVMConstInt(i1, 1, false);
    if (pattern->kind != AST_CALL || !pattern->a ||
        pattern->a->kind != AST_STATIC_ACCESS)
        return grove_llvm_emit_enum_payload_leaf_cond(g, pattern, value, value_ty);

    GroveStr enum_name = grove_llvm_recv_name_from_static_base(pattern->a->a);
    GroveAst *enum_decl = grove_llvm_find_enum_decl_backend(g, enum_name);
    GroveAst *variant = grove_llvm_find_enum_variant_backend(g, enum_decl, pattern->a->name);
    if (!enum_decl || !variant) return LLVMConstInt(i1, 0, false);

    LLVMValueRef tag = LLVMBuildExtractValue(g->b, value, 0, "match.tag");
    unsigned index = grove_llvm_enum_variant_index_backend(enum_decl, variant);
    LLVMValueRef want = LLVMConstInt(LLVMInt32TypeInContext(g->ctx), index, false);
    LLVMValueRef result = LLVMBuildICmp(g->b, LLVMIntEQ, tag, want, "match.is_variant");

    unsigned concrete_payload = 0;
    for (size_t i = 0; i < pattern->children.len && i < variant->children.len; ++i) {
        GroveAst *child_pattern = pattern->children.items[i];
        GroveAst *payload = variant->children.items[i];
        GroveType *payload_ty = payload && payload->kind == AST_PARAM
            ? grove_llvm_subst_type_for_decl(g, enum_decl, value_ty, payload->type)
            : NULL;
        if (!payload_ty || grove_llvm_concrete_type_is_unit(payload_ty)) continue;
        unsigned field = grove_llvm_enum_payload_field_offset_actual(g, enum_decl, value_ty,
                                                                       variant, concrete_payload++);
        LLVMValueRef child_value = LLVMBuildExtractValue(g->b, value, field, "match.payload");
        LLVMValueRef child_cond = grove_llvm_emit_enum_pattern_cond(g, child_pattern,
                                                                      child_value, payload_ty);
        result = LLVMBuildAnd(g->b, result, child_cond, "match.nested");
    }
    return result;
}

static void grove_llvm_bind_match_pattern_value(Gen *g, GroveAst *pattern,
                                                   LLVMValueRef value,
                                                   GroveType *value_ty) {
    if (!g || !pattern || !value_ty) return;
    value_ty = grove_llvm_subst_type_current(g, value_ty);
    if (!value_ty) return;

    if (pattern->kind == AST_PATTERN_WILDCARD) return;
    if (pattern->kind == AST_NAME) {
        if (grove_str_eq_c(pattern->name, "_")) return;
        Local *local = grove_arena_alloc(&g->c->arena, sizeof(Local), _Alignof(Local));
        local->name = pattern->name;
        local->grove_type = value_ty;
        local->type = grove_llvm_llvm_type(g, value_ty);
        local->decl = pattern->binding_decl ? pattern->binding_decl : pattern->c;
        local->immutable = false;
        if (grove_llvm_concrete_type_is_unit(value_ty)) {
            local->ptr = NULL;
            grove_llvm_bind_local(g, local);
            return;
        }
        LLVMValueRef ptr = LLVMBuildAlloca(g->b, local->type,
                                            grove_str_to_c(&g->c->arena, pattern->name));
        LLVMBuildStore(g->b, value, ptr);
        local->ptr = ptr;
        grove_llvm_bind_local(g, local);
        return;
    }

    /* A nested enum pattern is lowered from the aggregate value already
       extracted by its parent.  This is structural: no Result/Option/Value
       spelling is special-cased, and generic payload types are substituted
       from the concrete value at every level. */
    if (pattern->kind != AST_CALL || !pattern->a ||
        pattern->a->kind != AST_STATIC_ACCESS) return;
    GroveStr enum_name = grove_llvm_recv_name_from_static_base(pattern->a->a);
    GroveAst *enum_decl = grove_llvm_find_enum_decl_backend(g, enum_name);
    GroveAst *variant = grove_llvm_find_enum_variant_backend(g, enum_decl, pattern->a->name);
    if (!enum_decl || !variant) return;

    unsigned concrete_payload = 0;
    for (size_t i = 0; i < pattern->children.len && i < variant->children.len; ++i) {
        GroveAst *child_pattern = pattern->children.items[i];
        GroveAst *payload = variant->children.items[i];
        GroveType *payload_ty = payload && payload->kind == AST_PARAM
            ? grove_llvm_subst_type_for_decl(g, enum_decl, value_ty, payload->type)
            : NULL;
        if (!payload_ty) continue;
        if (grove_llvm_concrete_type_is_unit(payload_ty)) {
            grove_llvm_bind_match_pattern_value(g, child_pattern, NULL, payload_ty);
            continue;
        }
        unsigned field = grove_llvm_enum_payload_field_offset_actual(g, enum_decl, value_ty,
                                                                       variant, concrete_payload++);
        LLVMValueRef child_value = LLVMBuildExtractValue(g->b, value, field, "match.payload");
        grove_llvm_bind_match_pattern_value(g, child_pattern, child_value, payload_ty);
    }
}

static void grove_llvm_bind_match_arm_payloads(Gen *g, GroveAst *arm,
                                                LLVMValueRef matched,
                                                GroveType *match_ty) {
    if (!arm || !arm->a || !matched || !match_ty) return;
    grove_llvm_bind_match_pattern_value(g, arm->a, matched, match_ty);
}

void grove_llvm_emit_match_arm_body(Gen *g, GroveAst *arm, LLVMValueRef matched,
                                    GroveType *match_ty) {
    size_t old_locals = g->locals.len;
    grove_llvm_bind_match_arm_payloads(g, arm, matched, match_ty);
    if (arm && arm->b) {
        if (arm->b->kind == AST_BLOCK) grove_llvm_emit_stmt(g, arm->b);
        else grove_llvm_emit_expr(g, arm->b);
    }
    g->locals.len = old_locals;
}

LLVMValueRef grove_llvm_emit_numeric_match_cond(Gen *g, GroveAst *pat, LLVMValueRef matched, GroveType *match_ty) {
    if (!pat) return LLVMConstInt(LLVMInt1TypeInContext(g->ctx), 0, false);
    LLVMTypeRef ty = grove_llvm_llvm_type(g, match_ty);
    if (pat->kind == AST_PATTERN_WILDCARD) return LLVMConstInt(LLVMInt1TypeInContext(g->ctx), 1, false);
    if (pat->kind == AST_RANGE) {
        if (!pat->a || !pat->b) {
            grove_diag(g->c, GROVE_DIAG_ERROR, "E529", pat->span, "range match arms need both bounds", "open range pattern is not supported in match");
            return NULL;
        }
        LLVMValueRef lo = grove_llvm_emit_expr_expected(g, pat->a, match_ty);
        LLVMValueRef hi = grove_llvm_emit_expr_expected(g, pat->b, match_ty);
        if (!lo || !hi) return NULL;
        LLVMValueRef lower = NULL;
        LLVMValueRef upper = NULL;
        if (grove_llvm_llvm_is_float(ty)) {
            lower = LLVMBuildFCmp(g->b, LLVMRealOGE, matched, lo, "match.range.ge");
            upper = LLVMBuildFCmp(g->b, pat->flag ? LLVMRealOLE : LLVMRealOLT, matched, hi, pat->flag ? "match.range.le" : "match.range.lt");
        } else if (grove_llvm_type_is_unsigned_integer(match_ty)) {
            lower = LLVMBuildICmp(g->b, LLVMIntUGE, matched, lo, "match.range.ge");
            upper = LLVMBuildICmp(g->b, pat->flag ? LLVMIntULE : LLVMIntULT, matched, hi, pat->flag ? "match.range.le" : "match.range.lt");
        } else {
            lower = LLVMBuildICmp(g->b, LLVMIntSGE, matched, lo, "match.range.ge");
            upper = LLVMBuildICmp(g->b, pat->flag ? LLVMIntSLE : LLVMIntSLT, matched, hi, pat->flag ? "match.range.le" : "match.range.lt");
        }
        return LLVMBuildAnd(g->b, lower, upper, "match.range.cond");
    }
    LLVMValueRef want = grove_llvm_emit_expr_expected(g, pat, match_ty);
    if (!want) return NULL;
    if (grove_llvm_llvm_is_float(ty)) return LLVMBuildFCmp(g->b, LLVMRealOEQ, matched, want, "match.eq");
    return LLVMBuildICmp(g->b, LLVMIntEQ, matched, want, "match.eq");
}

void grove_llvm_emit_numeric_match_stmt(Gen *g, GroveAst *s, GroveType *match_ty) {
    LLVMValueRef matched = grove_llvm_emit_expr_expected(g, s->a, match_ty);
    if (!matched) return;
    LLVMBasicBlockRef endbb = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "match.end");

    for (size_t i = 0; i < s->children.len; ++i) {
        GroveAst *arm = s->children.items[i];
        bool wildcard = grove_llvm_match_arm_is_wildcard(arm);
        LLVMBasicBlockRef armbb = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "match.arm");
        LLVMBasicBlockRef nextbb = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "match.next");

        if (wildcard) {
            LLVMBuildBr(g->b, armbb);
        } else {
            LLVMValueRef cond = grove_llvm_emit_numeric_match_cond(g, arm ? arm->a : NULL, matched, match_ty);
            if (!cond) return;
            LLVMBuildCondBr(g->b, cond, armbb, nextbb);
        }

        LLVMPositionBuilderAtEnd(g->b, armbb);
        grove_llvm_emit_match_arm_body(g, arm, matched, match_ty);
        if (!LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(g->b))) LLVMBuildBr(g->b, endbb);

        LLVMPositionBuilderAtEnd(g->b, nextbb);
        if (wildcard) break;
    }

    if (!LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(g->b))) LLVMBuildBr(g->b, endbb);
    LLVMPositionBuilderAtEnd(g->b, endbb);
}

void grove_llvm_emit_enum_match_stmt(Gen *g, GroveAst *s, GroveType *match_ty, GroveAst *en) {
    LLVMValueRef matched = grove_llvm_emit_expr_expected(g, s->a, match_ty);
    if (!matched) return;
    LLVMBasicBlockRef endbb = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "match.end");
    bool has_wildcard = false;

    for (size_t i = 0; i < s->children.len; ++i) {
        GroveAst *arm = s->children.items[i];
        bool wildcard = grove_llvm_match_arm_is_wildcard(arm);
        GroveAst *variant = grove_llvm_match_arm_variant(g, match_ty, arm);
        LLVMBasicBlockRef armbb = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "match.arm");
        LLVMBasicBlockRef nextbb = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "match.next");

        if (wildcard) {
            has_wildcard = true;
            LLVMBuildBr(g->b, armbb);
        } else if (variant) {
            LLVMValueRef cond = grove_llvm_emit_enum_pattern_cond(g, arm->a, matched, match_ty);
            LLVMBuildCondBr(g->b, cond, armbb, nextbb);
        } else {
            grove_diag(g->c, GROVE_DIAG_ERROR, "E529", arm ? arm->span : s->span, "match arms must use enum variant patterns or '_'", "unsupported match arm pattern in backend");
            return;
        }

        LLVMPositionBuilderAtEnd(g->b, armbb);
        grove_llvm_emit_match_arm_body(g, arm, matched, match_ty);
        if (!LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(g->b))) LLVMBuildBr(g->b, endbb);

        LLVMPositionBuilderAtEnd(g->b, nextbb);
        if (wildcard) break;
    }

    if (!LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(g->b))) LLVMBuildBr(g->b, endbb);
    (void)has_wildcard;
    LLVMPositionBuilderAtEnd(g->b, endbb);
}

GroveStr grove_llvm_backend_static_str(const char *s) {
    GroveStr out = { (char *)s, strlen(s) };
    return out;
}

LLVMValueRef grove_llvm_emit_general_match_cond(Gen *g, GroveAst *pat, GroveAst *arm, GroveStr tmp_name) {
    if (!pat) return LLVMConstInt(LLVMInt1TypeInContext(g->ctx), 0, false);
    if (pat->kind == AST_PATTERN_WILDCARD) return LLVMConstInt(LLVMInt1TypeInContext(g->ctx), 1, false);
    if (pat->kind == AST_RANGE) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E529", pat->span,
                  "range match arms require a numeric match value",
                  "range pattern used with non-numeric match value");
        return NULL;
    }
    GroveAst lhs = {0};
    lhs.kind = AST_NAME;
    lhs.span = pat->span;
    lhs.name = tmp_name;
    GroveAst eq = {0};
    eq.kind = AST_BINARY;
    eq.span = pat->span;
    eq.name = grove_llvm_backend_static_str("==");
    eq.a = &lhs;
    eq.b = pat;
    eq.c = arm ? arm->match_eq_target : NULL;
    eq.type = grove_type(g->c, TYPE_BOOL, pat->span);
    LLVMValueRef cond = grove_llvm_emit_binary(g, &eq);
    if (!cond) return NULL;
    if (LLVMTypeOf(cond) != LLVMInt1TypeInContext(g->ctx)) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E529", pat->span,
                  "match pattern equality must produce Bool",
                  "match pattern '==' did not lower to Bool");
        return NULL;
    }
    return cond;
}

void grove_llvm_emit_general_match_stmt(Gen *g, GroveAst *s, GroveType *match_ty) {
    LLVMTypeRef ty = grove_llvm_llvm_type(g, match_ty);
    LLVMValueRef matched = grove_llvm_emit_expr_expected(g, s->a, match_ty);
    if (!matched) return;

    LLVMValueRef slot = LLVMBuildAlloca(g->b, ty, "match.value.addr");
    LLVMBuildStore(g->b, matched, slot);

    GroveStr tmp_name = grove_llvm_backend_static_str("__grove_match_value");
    Local *tmp = grove_arena_alloc(&g->c->arena, sizeof(Local), _Alignof(Local));
    tmp->name = tmp_name;
    tmp->ptr = slot;
    tmp->type = ty;
    tmp->grove_type = match_ty;
    tmp->immutable = true;
    size_t old_locals = g->locals.len;
    grove_llvm_bind_local(g, tmp);

    LLVMBasicBlockRef endbb = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "match.end");

    for (size_t i = 0; i < s->children.len; ++i) {
        GroveAst *arm = s->children.items[i];
        bool wildcard = grove_llvm_match_arm_is_wildcard(arm);
        LLVMBasicBlockRef armbb = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "match.arm");
        LLVMBasicBlockRef nextbb = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "match.next");

        if (wildcard) {
            LLVMBuildBr(g->b, armbb);
        } else {
            LLVMValueRef cond = grove_llvm_emit_general_match_cond(g, arm ? arm->a : NULL, arm, tmp_name);
            if (!cond) { g->locals.len = old_locals; return; }
            LLVMBuildCondBr(g->b, cond, armbb, nextbb);
        }

        LLVMPositionBuilderAtEnd(g->b, armbb);
        grove_llvm_emit_match_arm_body(g, arm, matched, match_ty);
        if (!LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(g->b))) LLVMBuildBr(g->b, endbb);

        LLVMPositionBuilderAtEnd(g->b, nextbb);
        if (wildcard) break;
    }

    if (!LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(g->b))) LLVMBuildBr(g->b, endbb);
    LLVMPositionBuilderAtEnd(g->b, endbb);
    g->locals.len = old_locals;
}

void grove_llvm_emit_match_stmt(Gen *g, GroveAst *s) {
    GroveType *match_ty = grove_llvm_expr_type(g, s->a);
    if (!match_ty) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E539", s->span, "match lowering needs a semantic value type", "match type invariant was violated before LLVM lowering");
        return;
    }
    match_ty = grove_llvm_subst_type_current(g, match_ty);
    if (grove_llvm_type_is_numeric(match_ty)) {
        grove_llvm_emit_numeric_match_stmt(g, s, match_ty);
        return;
    }
    /*
       Pattern dispatch is type-directed, not a closed list of backend kinds.
       Numeric values keep their direct comparison lowering, and enum variant
       patterns keep their tag lowering. Every other value is lowered through
       the equality operator selected by semantic analysis and recorded on
       each match arm. This includes slices, structs with user-defined `==`,
       booleans, pointers, and future comparable types without a backend
       whitelist or a String-specific path.
    */
    if (match_ty->kind == TYPE_NAMED || match_ty->kind == TYPE_GENERIC) {
        GroveAst *en = grove_llvm_find_enum_decl_backend(g, match_ty->name);
        if (en) {
            grove_llvm_emit_enum_match_stmt(g, s, match_ty, en);
            return;
        }
    }
    grove_llvm_emit_general_match_stmt(g, s, match_ty);
}

static GroveStr grove_llvm_when_subject_name(void) {
    return grove_llvm_backend_static_str("__grove_when_subject");
}

static bool grove_llvm_when_subject_is_enum(Gen *g, GroveType *subject_ty,
                                             GroveAst **out_enum) {
    if (out_enum) *out_enum = NULL;
    if (!subject_ty || !(subject_ty->kind == TYPE_NAMED || subject_ty->kind == TYPE_GENERIC)) return false;
    GroveAst *en = grove_llvm_find_enum_decl_backend(g, subject_ty->name);
    if (!en) return false;
    if (out_enum) *out_enum = en;
    return true;
}

static LLVMValueRef grove_llvm_emit_when_condition(Gen *g, GroveAst *w,
                                                    GroveAst *arm,
                                                    LLVMValueRef matched,
                                                    GroveType *subject_ty,
                                                    GroveAst *enum_decl,
                                                    GroveStr subject_name) {
    LLVMTypeRef i1 = LLVMInt1TypeInContext(g->ctx);
    if (!arm || !arm->a) return LLVMConstInt(i1, 0, false);
    if (arm->a->kind == AST_PATTERN_WILDCARD) return LLVMConstInt(i1, 1, false);
    if (!w->when_has_subject) {
        LLVMValueRef cond = grove_llvm_emit_expr(g, arm->a);
        return grove_llvm_cast_value_typed(g, cond, grove_llvm_expr_type(g, arm->a), i1,
                                           grove_type(g->c, TYPE_BOOL, arm->span), "when.cond");
    }
    if (arm->when_relative) {
        GroveAst lhs = {0};
        lhs.kind = AST_NAME;
        lhs.name = subject_name;
        lhs.type = subject_ty;
        lhs.span = arm->a->span;
        GroveAst test = *arm->a;
        test.a = &lhs;
        test.c = arm->match_eq_target;
        LLVMValueRef cond = grove_llvm_emit_binary(g, &test);
        return grove_llvm_cast_value_typed(g, cond, grove_llvm_expr_type(g, &test), i1,
                                           grove_type(g->c, TYPE_BOOL, arm->span), "when.relative");
    }
    if (enum_decl) {
        GroveAst *variant = grove_llvm_match_arm_variant(g, subject_ty, arm);
        if (!variant) {
            grove_diag(g->c, GROVE_DIAG_ERROR, "E529", arm->span,
                       "when arms for an enum subject must use variants or else",
                       "unsupported enum when arm pattern");
            return NULL;
        }
        LLVMValueRef tag = LLVMBuildExtractValue(g->b, matched, 0, "when.tag");
        LLVMValueRef want = LLVMConstInt(LLVMInt32TypeInContext(g->ctx),
                                         grove_llvm_enum_variant_index_backend(enum_decl, variant), false);
        return LLVMBuildICmp(g->b, LLVMIntEQ, tag, want, "when.is_variant");
    }
    if (grove_llvm_type_is_numeric(subject_ty))
        return grove_llvm_emit_numeric_match_cond(g, arm->a, matched, subject_ty);
    return grove_llvm_emit_general_match_cond(g, arm->a, arm, subject_name);
}

static LLVMValueRef grove_llvm_prepare_when_subject(Gen *g, GroveAst *w,
                                                     GroveType **out_type,
                                                     GroveStr *out_name,
                                                     size_t *out_locals) {
    if (out_type) *out_type = NULL;
    if (out_name) *out_name = (GroveStr){0};
    if (out_locals) *out_locals = g->locals.len;
    if (!w->when_has_subject) return NULL;
    GroveType *ty = grove_llvm_subst_type_current(g, grove_llvm_expr_type(g, w->a));
    if (!ty) return NULL;
    LLVMTypeRef llvm_ty = grove_llvm_llvm_type(g, ty);
    LLVMValueRef value = grove_llvm_emit_expr_expected(g, w->a, ty);
    if (!value) return NULL;
    LLVMValueRef slot = LLVMBuildAlloca(g->b, llvm_ty, "when.subject.addr");
    LLVMBuildStore(g->b, value, slot);
    Local *tmp = grove_arena_alloc(&g->c->arena, sizeof(Local), _Alignof(Local));
    tmp->name = grove_llvm_when_subject_name();
    tmp->ptr = slot;
    tmp->type = llvm_ty;
    tmp->grove_type = ty;
    tmp->immutable = true;
    grove_llvm_bind_local(g, tmp);
    if (out_type) *out_type = ty;
    if (out_name) *out_name = tmp->name;
    return LLVMBuildLoad2(g->b, llvm_ty, slot, "when.subject");
}

static LLVMValueRef grove_llvm_emit_when_arm_value(Gen *g, GroveAst *arm,
                                                    LLVMValueRef matched,
                                                    GroveType *subject_ty,
                                                    GroveType *expected) {
    size_t old_locals = g->locals.len;
    if (subject_ty) grove_llvm_bind_match_arm_payloads(g, arm, matched, subject_ty);
    LLVMValueRef value = NULL;
    if (arm && arm->b) {
        if (arm->b->kind == AST_BLOCK) value = grove_llvm_emit_block_value(g, arm->b, expected);
        else value = grove_llvm_emit_expr_expected(g, arm->b, expected);
    }
    g->locals.len = old_locals;
    return value;
}

void grove_llvm_emit_when_stmt(Gen *g, GroveAst *w) {
    if (!g || !w) return;
    GroveType *subject_ty = NULL;
    GroveStr subject_name = {0};
    size_t old_locals = g->locals.len;
    LLVMValueRef matched = grove_llvm_prepare_when_subject(g, w, &subject_ty, &subject_name, &old_locals);
    if (w->when_has_subject && !matched) return;
    GroveAst *enum_decl = NULL;
    (void)grove_llvm_when_subject_is_enum(g, subject_ty, &enum_decl);
    LLVMBasicBlockRef endbb = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "when.end");

    for (size_t i = 0; i < w->children.len; ++i) {
        GroveAst *arm = w->children.items[i];
        LLVMBasicBlockRef armbb = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "when.arm");
        LLVMBasicBlockRef nextbb = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "when.next");
        bool fallback = arm && arm->a && arm->a->kind == AST_PATTERN_WILDCARD;
        if (fallback) LLVMBuildBr(g->b, armbb);
        else {
            LLVMValueRef cond = grove_llvm_emit_when_condition(g, w, arm, matched, subject_ty,
                                                                enum_decl, subject_name);
            if (!cond) { g->locals.len = old_locals; return; }
            LLVMBuildCondBr(g->b, cond, armbb, nextbb);
        }
        LLVMPositionBuilderAtEnd(g->b, armbb);
        grove_llvm_emit_match_arm_body(g, arm, matched, subject_ty);
        if (!LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(g->b))) LLVMBuildBr(g->b, endbb);
        LLVMPositionBuilderAtEnd(g->b, nextbb);
        if (fallback) break;
    }
    if (!LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(g->b))) LLVMBuildBr(g->b, endbb);
    LLVMPositionBuilderAtEnd(g->b, endbb);
    g->locals.len = old_locals;
}

LLVMValueRef grove_llvm_emit_when_expr(Gen *g, GroveAst *w) {
    if (!g || !w) return NULL;
    GroveType *result_ty = grove_llvm_subst_type_current(g, w->type ? w->type : grove_llvm_expr_type(g, w));
    if (!result_ty || result_ty->kind == TYPE_UNIT) { grove_llvm_emit_when_stmt(g, w); return NULL; }
    LLVMTypeRef result_llvm = grove_llvm_llvm_type(g, result_ty);
    LLVMValueRef result_slot = LLVMBuildAlloca(g->b, result_llvm, "when.result.addr");
    GroveType *subject_ty = NULL;
    GroveStr subject_name = {0};
    size_t old_locals = g->locals.len;
    LLVMValueRef matched = grove_llvm_prepare_when_subject(g, w, &subject_ty, &subject_name, &old_locals);
    if (w->when_has_subject && !matched) return NULL;
    GroveAst *enum_decl = NULL;
    (void)grove_llvm_when_subject_is_enum(g, subject_ty, &enum_decl);
    LLVMBasicBlockRef endbb = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "when.expr.end");

    for (size_t i = 0; i < w->children.len; ++i) {
        GroveAst *arm = w->children.items[i];
        LLVMBasicBlockRef armbb = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "when.expr.arm");
        LLVMBasicBlockRef nextbb = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "when.expr.next");
        bool fallback = arm && arm->a && arm->a->kind == AST_PATTERN_WILDCARD;
        if (fallback) LLVMBuildBr(g->b, armbb);
        else {
            LLVMValueRef cond = grove_llvm_emit_when_condition(g, w, arm, matched, subject_ty,
                                                                enum_decl, subject_name);
            if (!cond) { g->locals.len = old_locals; return NULL; }
            LLVMBuildCondBr(g->b, cond, armbb, nextbb);
        }
        LLVMPositionBuilderAtEnd(g->b, armbb);
        LLVMValueRef value = grove_llvm_emit_when_arm_value(g, arm, matched, subject_ty, result_ty);
        if (!LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(g->b))) {
            if (value) LLVMBuildStore(g->b, value, result_slot);
            LLVMBuildBr(g->b, endbb);
        }
        LLVMPositionBuilderAtEnd(g->b, nextbb);
        if (fallback) break;
    }
    if (!LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(g->b))) LLVMBuildBr(g->b, endbb);
    LLVMPositionBuilderAtEnd(g->b, endbb);
    g->locals.len = old_locals;
    return LLVMBuildLoad2(g->b, result_llvm, result_slot, "when.result");
}

void grove_llvm_emit_for_range(Gen *g, GroveAst *s) {
    if (!s || !s->a || s->a->kind != AST_RANGE) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E525", s ? s->span : (GroveSpan){0}, "backend currently lowers range-based for loops", "unsupported non-range for loop in backend");
        return;
    }
    GroveAst *range = s->a;
    GroveType *loop_ty = grove_llvm_expr_type(g, range->a);
    if (!loop_ty || !grove_llvm_type_is_numeric(loop_ty)) loop_ty = grove_type(g->c, TYPE_I32, s->span);
    LLVMTypeRef ty = grove_llvm_llvm_type(g, loop_ty);
    bool infinite = range->b == NULL;
    LLVMValueRef start = grove_llvm_emit_expr_expected(g, range->a, loop_ty);
    LLVMValueRef endv_initial = infinite ? NULL : grove_llvm_emit_expr_expected(g, range->b, loop_ty);
    LLVMValueRef stepv_initial = range->c ? grove_llvm_emit_expr_expected(g, range->c, loop_ty) : LLVMConstInt(ty, 1, true);
    if (!start || (!infinite && !endv_initial) || !stepv_initial) return;

    LLVMValueRef slot = LLVMBuildAlloca(g->b, ty, grove_str_to_c(&g->c->arena, s->name));
    LLVMBuildStore(g->b, start, slot);
    Local *l = grove_arena_alloc(&g->c->arena, sizeof(Local), _Alignof(Local));
    l->name = s->name; l->ptr = slot; l->type = ty; l->grove_type = loop_ty; l->immutable = false;
    size_t old_locals_len = g->locals.len;
    grove_llvm_bind_local(g, l);

    LLVMBasicBlockRef condbb = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "for.cond");
    LLVMBasicBlockRef bodybb = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "for.body");
    LLVMBasicBlockRef stepbb = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "for.step");
    LLVMBasicBlockRef endbb = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "for.end");
    LLVMBuildBr(g->b, condbb);

    LLVMPositionBuilderAtEnd(g->b, condbb);
    if (infinite) {
        LLVMBuildBr(g->b, bodybb);
    } else {
        LLVMValueRef cur = LLVMBuildLoad2(g->b, ty, slot, "for.cur");
        LLVMValueRef endv = grove_llvm_emit_expr_expected(g, range->b, loop_ty);
        LLVMValueRef stepv = range->c ? grove_llvm_emit_expr_expected(g, range->c, loop_ty) : LLVMConstInt(ty, 1, true);
        LLVMValueRef zero = LLVMConstInt(ty, 0, true);
        LLVMValueRef step_nonneg = NULL;
        LLVMValueRef cond_pos = NULL;
        LLVMValueRef cond_neg = NULL;
        if (grove_llvm_llvm_is_float(ty)) {
            step_nonneg = LLVMBuildFCmp(g->b, LLVMRealOGE, stepv, LLVMConstReal(ty, 0.0), "step.nonneg");
            cond_pos = LLVMBuildFCmp(g->b, range->flag ? LLVMRealOLE : LLVMRealOLT, cur, endv, range->flag ? "for.le" : "for.lt");
            cond_neg = LLVMBuildFCmp(g->b, range->flag ? LLVMRealOGE : LLVMRealOGT, cur, endv, range->flag ? "for.ge" : "for.gt");
        } else if (grove_llvm_type_is_unsigned_integer(loop_ty)) {
            step_nonneg = LLVMConstInt(LLVMInt1TypeInContext(g->ctx), 1, false);
            cond_pos = LLVMBuildICmp(g->b, range->flag ? LLVMIntULE : LLVMIntULT, cur, endv, range->flag ? "for.le" : "for.lt");
            cond_neg = LLVMBuildICmp(g->b, range->flag ? LLVMIntUGE : LLVMIntUGT, cur, endv, range->flag ? "for.ge" : "for.gt");
        } else {
            step_nonneg = LLVMBuildICmp(g->b, LLVMIntSGE, stepv, zero, "step.nonneg");
            cond_pos = LLVMBuildICmp(g->b, range->flag ? LLVMIntSLE : LLVMIntSLT, cur, endv, range->flag ? "for.le" : "for.lt");
            cond_neg = LLVMBuildICmp(g->b, range->flag ? LLVMIntSGE : LLVMIntSGT, cur, endv, range->flag ? "for.ge" : "for.gt");
        }
        LLVMValueRef cond = LLVMBuildSelect(g->b, step_nonneg, cond_pos, cond_neg, "for.condv");
        LLVMBuildCondBr(g->b, cond, bodybb, endbb);
    }

    LLVMPositionBuilderAtEnd(g->b, bodybb);
    GroveLoopTarget *target = grove_arena_alloc(&g->c->arena, sizeof(GroveLoopTarget), _Alignof(GroveLoopTarget));
    target->break_block = endbb;
    target->continue_block = stepbb;
    grove_vec_push(&g->loops, target);
    grove_llvm_emit_stmt(g, s->b);
    g->loops.len--;
    if (!LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(g->b))) LLVMBuildBr(g->b, stepbb);

    LLVMPositionBuilderAtEnd(g->b, stepbb);
    LLVMValueRef cur = LLVMBuildLoad2(g->b, ty, slot, "for.cur2");
    LLVMValueRef stepv = range->c ? grove_llvm_emit_expr_expected(g, range->c, loop_ty) : LLVMConstInt(ty, 1, true);
    LLVMValueRef next = grove_llvm_llvm_is_float(ty) ? LLVMBuildFAdd(g->b, cur, stepv, "for.next") : LLVMBuildAdd(g->b, cur, stepv, "for.next");
    LLVMBuildStore(g->b, next, slot);
    LLVMBuildBr(g->b, condbb);

    LLVMPositionBuilderAtEnd(g->b, endbb);
    g->locals.len = old_locals_len;
}


void grove_llvm_bind_tuple_pattern_value(Gen *g, GroveAst *pattern,
                                                 GroveType *tuple_ty,
                                                 LLVMValueRef value,
                                                 bool immutable) {
    if (!g || !pattern || pattern->kind != AST_TUPLE_PATTERN || !tuple_ty ||
        tuple_ty->kind != TYPE_TUPLE || !value) return;
    for (size_t i = 0; i < pattern->children.len && i < tuple_ty->args.len; ++i) {
        GroveAst *part = pattern->children.items[i];
        if (!part || part->kind == AST_PATTERN_WILDCARD) continue;
        GroveType *field_ty = grove_llvm_subst_type_current(g, tuple_ty->args.items[i]);
        LLVMValueRef field = LLVMBuildExtractValue(g->b, value, (unsigned)i, "tuple.bind.field");
        if (part->kind == AST_TUPLE_PATTERN) {
            grove_llvm_bind_tuple_pattern_value(g, part, field_ty, field, immutable);
            continue;
        }
        if (part->kind != AST_PATTERN_BIND) continue;
        LLVMTypeRef llvm_ty = grove_llvm_llvm_type(g, field_ty);
        Local *l = grove_arena_alloc(&g->c->arena, sizeof(Local), _Alignof(Local));
        l->name = part->name;
        l->type = llvm_ty;
        l->grove_type = field_ty;
        l->decl = part;
        l->immutable = immutable;
        if (grove_llvm_concrete_type_is_unit(field_ty)) {
            l->ptr = NULL;
        } else {
            l->ptr = LLVMBuildAlloca(g->b, llvm_ty, grove_str_to_c(&g->c->arena, part->name));
            LLVMBuildStore(g->b, field, l->ptr);
        }
        grove_llvm_bind_local(g, l);
    }
}

void grove_llvm_emit_deferred_from(Gen *g, size_t floor) {
    if (!g) return;
    /* Defers are registered in source order and run in reverse order when
       their lexical scope exits.  Bindings were resolved when the defer was
       declared, so a later `delete name` never changes what this expression
       refers to. */
    for (size_t i = g->deferred.len; i > floor; --i) {
        GroveAst *d = g->deferred.items[i - 1];
        if (!d || d->kind != AST_DEFER || !d->a) continue;
        if (d->a->kind == AST_BLOCK) grove_llvm_emit_stmt(g, d->a);
        else grove_llvm_emit_expr(g, d->a);
        if (g->b && LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(g->b))) return;
    }
}

void grove_llvm_emit_stmt(Gen *g, GroveAst *s) {
    if (!s || g->c->had_error) return;
    switch (s->kind) {
        case AST_BLOCK: {
            size_t saved_locals = g->locals.len;
            size_t defer_floor = g->deferred.len;
            /* Function declarations are hoisted within their lexical block.
               Slots precede closure construction so recursive closures always
               capture a stable storage address. */
            grove_llvm_emit_local_block_declarations(g, s);
            for (size_t i = 0; i < s->children.len; ++i) {
                GroveAst *item = s->children.items[i];
                if (item && item->kind == AST_DEFER) {
                    grove_vec_push(&g->deferred, item);
                    continue;
                }
                if (!grove_llvm_is_local_compile_item(item)) grove_llvm_emit_stmt(g, item);
                if (g->b && LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(g->b))) break;
            }
            if (!g->b || !LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(g->b)))
                grove_llvm_emit_deferred_from(g, defer_floor);
            g->deferred.len = defer_floor;
            g->locals.len = saved_locals;
            break;
        }
        case AST_VAR: {
            GroveType *bt = s->type ? s->type : grove_llvm_expr_type(g, s->a);
            bt = grove_llvm_subst_type_current(g, bt);
            if (s->b && s->b->kind == AST_TUPLE_PATTERN) {
                LLVMValueRef tuple_value = grove_llvm_emit_expr_expected(g, s->a, bt);
                grove_llvm_bind_tuple_pattern_value(g, s->b, bt, tuple_value, s->flag);
                break;
            }
            if (!bt) bt = grove_type(g->c, TYPE_I64, s->span);
            LLVMTypeRef ty = grove_llvm_llvm_type(g, bt);
            Local *l = grove_arena_alloc(&g->c->arena, sizeof(Local), _Alignof(Local));
            l->name = s->name; l->type = ty; l->grove_type = bt; l->decl = s; l->immutable = s->flag;
            if (grove_llvm_concrete_type_is_unit(bt)) {
                /* Keep the lexical binding without trying to alloca LLVM's
                   void type. */
                l->ptr = NULL;
                grove_llvm_bind_local(g, l);
                break;
            }
            LLVMValueRef ptr = LLVMBuildAlloca(g->b, ty, grove_str_to_c(&g->c->arena, s->name));
            l->ptr = ptr;
            grove_llvm_bind_local(g, l);
            LLVMValueRef val = grove_llvm_emit_expr_expected(g, s->a, bt);
            if (val) LLVMBuildStore(g->b, val, ptr);
            break;
        }
        case AST_ASSIGN: {
            LLVMValueRef ptr = grove_llvm_emit_lvalue(g, s->a);
            GroveType *bt = grove_llvm_expr_type(g, s->a);
            LLVMValueRef val = grove_llvm_emit_expr_expected(g, s->b, bt);
            if (ptr && val && s->name.data && s->name.len == 2 && s->name.data[1] == '=') {
                LLVMValueRef old = LLVMBuildLoad2(g->b, grove_llvm_llvm_type(g, bt), ptr, "compound_old");
                LLVMValueRef rhs = grove_llvm_emit_expr_expected(g, s->b, bt);
                if (rhs) {
                    LLVMTypeRef dst = grove_llvm_wider_numeric_type(g, LLVMTypeOf(old), LLVMTypeOf(rhs));
                    old = grove_llvm_numeric_cast_typed(g, old, bt, dst, bt, "compound_lhs");
                    rhs = grove_llvm_numeric_cast_typed(g, rhs, grove_llvm_expr_type(g, s->b), dst, bt, "compound_rhs");
                    bool fp = grove_llvm_llvm_is_float(dst);
                    bool unsigned_int_op = grove_llvm_type_is_unsigned_integer(grove_llvm_subst_type_current(g, bt));
                    if (s->name.data[0] == '+') val = fp ? LLVMBuildFAdd(g->b, old, rhs, "addeq") : LLVMBuildAdd(g->b, old, rhs, "addeq");
                    else if (s->name.data[0] == '-') val = fp ? LLVMBuildFSub(g->b, old, rhs, "subeq") : LLVMBuildSub(g->b, old, rhs, "subeq");
                    else if (s->name.data[0] == '*') val = fp ? LLVMBuildFMul(g->b, old, rhs, "muleq") : LLVMBuildMul(g->b, old, rhs, "muleq");
                    else if (s->name.data[0] == '/') val = fp ? LLVMBuildFDiv(g->b, old, rhs, "diveq") : (unsigned_int_op ? LLVMBuildUDiv(g->b, old, rhs, "udiveq") : LLVMBuildSDiv(g->b, old, rhs, "diveq"));
                    else if (s->name.data[0] == '%') val = fp ? LLVMBuildFRem(g->b, old, rhs, "modeq") : (unsigned_int_op ? LLVMBuildURem(g->b, old, rhs, "umodeq") : LLVMBuildSRem(g->b, old, rhs, "modeq"));
                    val = grove_llvm_cast_value_typed(g, val, bt, grove_llvm_llvm_type(g, bt), bt, "compound_cast");
                }
            }
            if (ptr && val) LLVMBuildStore(g->b, val, ptr);
            break;
        }
        case AST_RETURN: {
            grove_llvm_emit_deferred_from(g, 0);
            if (g->b && LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(g->b))) break;
            LLVMTypeRef ret_ty = LLVMGetReturnType(LLVMGlobalGetValueType(g->current_fn));
            if (LLVMGetTypeKind(ret_ty) == LLVMVoidTypeKind) { LLVMBuildRetVoid(g->b); break; }
            if (g->current_return_type && g->current_return_type->kind == TYPE_UNIT) { LLVMBuildRet(g->b, grove_llvm_zero_i32(g)); break; }
            LLVMValueRef rv = grove_llvm_emit_expr_expected(g, s->a, g->current_return_type);
            if (rv) LLVMBuildRet(g->b, rv);
            break;
        }
        case AST_BREAK:
        case AST_CONTINUE: {
            if (!g->loops.len) {
                grove_diag(g->c, GROVE_DIAG_ERROR, "E530", s->span,
                           "use this statement inside a for loop",
                           "%s used outside a loop", s->kind == AST_BREAK ? "break" : "continue");
                break;
            }
            GroveLoopTarget *target = g->loops.items[g->loops.len - 1];
            LLVMBuildBr(g->b, s->kind == AST_BREAK ? target->break_block : target->continue_block);
            break;
        }
        case AST_EXPR_STMT:
            grove_llvm_emit_expr(g, s->a); break;
        case AST_FOR:
            grove_llvm_emit_for_range(g, s);
            break;
        case AST_MATCH:
            grove_llvm_emit_match_stmt(g, s);
            break;
        case AST_WHEN:
            grove_llvm_emit_when_stmt(g, s);
            break;
        case AST_DELETE:
            /* Deletion is a semantic visibility operation.  Resolved uses
               retain declaration identity, so no runtime destruction or
               backend spelling-based removal is required. */
            break;
        case AST_DEFER:
            /* Blocks register defer nodes before regular statement lowering. */
            grove_vec_push(&g->deferred, s);
            break;
        case AST_COMPTIME_IF: {
            GroveAst *selected = grove_llvm_backend_select_comptime_branch(g, s);
            if (selected) grove_llvm_emit_stmt(g, selected);
            break;
        }
        case AST_IF: {
            LLVMValueRef cond = grove_llvm_emit_expr(g, s->a);
            if (!cond) break;
            cond = grove_llvm_cast_value_typed(g, cond, grove_llvm_expr_type(g, s->a), LLVMInt1TypeInContext(g->ctx), grove_type(g->c, TYPE_BOOL, s->span), "ifcond");
            if (!cond) break;
            LLVMBasicBlockRef thenbb = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "then");
            LLVMBasicBlockRef elsebb = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "else");
            LLVMBasicBlockRef endbb = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "ifend");
            LLVMBuildCondBr(g->b, cond, thenbb, elsebb);
            LLVMPositionBuilderAtEnd(g->b, thenbb);
            grove_llvm_emit_stmt(g, s->b);
            if (!LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(g->b))) LLVMBuildBr(g->b, endbb);
            LLVMPositionBuilderAtEnd(g->b, elsebb);
            grove_llvm_emit_stmt(g, s->c);
            if (!LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(g->b))) LLVMBuildBr(g->b, endbb);
            LLVMPositionBuilderAtEnd(g->b, endbb);
            break;
        }
        default:
            grove_diag(g->c, GROVE_DIAG_ERROR, "E508", s->span, "use this statement form in code paths that the backend can lower", "invalid statement lowering");
            break;
    }
}

void grove_llvm_emit_c_export_wrapper(Gen *g, FnSym *fs) {
    if (!fs || !fs->node || !fs->node->is_export || !grove_llvm_ast_abi_is_c(fs->node) || fs->c_wrapper_emitted) return;
    LLVMTypeRef fty = LLVMGlobalGetValueType(fs->value);
    char *cname = grove_arena_strndup(&g->c->arena, fs->node->name.data, fs->node->name.len);
    LLVMValueRef existing = LLVMGetNamedFunction(g->mod, cname);
    if (existing && existing != fs->value) { fs->c_wrapper_emitted = true; return; }
    LLVMValueRef wrap = existing ? existing : LLVMAddFunction(g->mod, cname, fty);
    LLVMSetLinkage(wrap, LLVMExternalLinkage);
    LLVMSetFunctionCallConv(wrap, LLVMCCallConv);
    if (LLVMCountBasicBlocks(wrap) > 0) { fs->c_wrapper_emitted = true; return; }

    LLVMValueRef saved_fn = g->current_fn;
    LLVMBasicBlockRef saved_block = g->b ? LLVMGetInsertBlock(g->b) : NULL;
    g->current_fn = wrap;
    LLVMBasicBlockRef entry = LLVMAppendBasicBlockInContext(g->ctx, wrap, "entry");
    LLVMPositionBuilderAtEnd(g->b, entry);
    unsigned argc = LLVMCountParams(wrap);
    LLVMValueRef *args = argc ? malloc(sizeof(LLVMValueRef) * argc) : NULL;
    for (unsigned i = 0; i < argc; ++i) args[i] = LLVMGetParam(wrap, i);
    LLVMTypeRef ret = LLVMGetReturnType(fty);
    LLVMValueRef call = LLVMBuildCall2(g->b, fty, fs->value, args, argc, LLVMGetTypeKind(ret) == LLVMVoidTypeKind ? "" : "ret");
    if (fs->node->is_export && grove_llvm_ast_abi_is_c(fs->node)) LLVMSetInstructionCallConv(call, LLVMCCallConv);
    if (LLVMGetTypeKind(ret) == LLVMVoidTypeKind) LLVMBuildRetVoid(g->b);
    else LLVMBuildRet(g->b, call);
    free(args);
    fs->c_wrapper_emitted = true;
    g->current_fn = saved_fn;
    if (saved_block) LLVMPositionBuilderAtEnd(g->b, saved_block);
}

void grove_llvm_emit_function_sym(Gen *g, FnSym *fs) {
    GroveAst *fn = fs ? fs->node : NULL;
    if (!fn || grove_llvm_fn_is_macro_declaration(fn)) return;
    grove_llvm_ensure_backend_implicit_method_param_types(g, fn);
    GroveStr intr = {0};
    if (grove_llvm_has_attr_intrinsic(fn, &intr)) return;

    if (fn->is_extern && !fn->a) return;
    if (!fs || !fn->a) return;
    if (fs->emitted || fs->emitting) return;

    fs->emitting = true;
    grove_vec_push(&g->emission_stack, fs);

    LLVMValueRef saved_fn = g->current_fn;
    GroveType *saved_return_type = g->current_return_type;
    GroveVec saved_locals = g->locals;
    GroveVec saved_frame_locals = g->frame_locals;
    GroveVec saved_deferred = g->deferred;
    GroveVec saved_loops = g->loops;
    LLVMBasicBlockRef saved_block = g->b ? LLVMGetInsertBlock(g->b) : NULL;
    GroveAst *saved_subst_decl = g->subst_decl;
    GroveType *saved_subst_actual = g->subst_actual;

    g->subst_decl = fs->actual ? fn : NULL;
    g->subst_actual = fs->actual;
    g->current_fn = fs->value;
    g->current_return_type = grove_llvm_subst_type_for_decl(g, fn, fs->actual, fn->type);
    g->locals = (GroveVec){0};
    g->frame_locals = (GroveVec){0};
    g->deferred = (GroveVec){0};
    g->loops = (GroveVec){0};

    LLVMBasicBlockRef entry = LLVMAppendBasicBlockInContext(g->ctx, g->current_fn, "entry");
    LLVMPositionBuilderAtEnd(g->b, entry);

    unsigned arg_index = 0;
    for (size_t i = 0; i < fn->children.len; ++i) {
        GroveAst *p = fn->children.items[i];
        if (!grove_llvm_is_value_param(p)) continue;
        LLVMValueRef arg = LLVMGetParam(g->current_fn, arg_index++);
        GroveType *pt = grove_llvm_param_concrete_type(g, fn, fs->actual, p);
        LLVMTypeRef ty = grove_llvm_llvm_type(g, pt);
        if (p->a && p->a->kind == AST_TUPLE_PATTERN) {
            LLVMValueRef tuple_value = p->flag ? LLVMBuildLoad2(g->b, ty, arg, "tuple.param.load") : arg;
            grove_llvm_bind_tuple_pattern_value(g, p->a, pt, tuple_value, false);
            continue;
        }
        LLVMValueRef ptr = NULL;
        if (p->flag) {
            ptr = arg;
        } else {
            ptr = LLVMBuildAlloca(g->b, ty, grove_str_to_c(&g->c->arena, p->name));
            LLVMBuildStore(g->b, arg, ptr);
        }
        Local *l = grove_arena_alloc(&g->c->arena, sizeof(Local), _Alignof(Local));
        l->name = p->name;
        l->ptr = ptr;
        l->type = ty;
        l->grove_type = pt;
        l->decl = p;
        l->immutable = p->is_const_param;
        grove_llvm_bind_local(g, l);
    }

    grove_llvm_emit_stmt(g, fn->a);

    if (!g->c->had_error && !LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(g->b))) {
        grove_llvm_emit_deferred_from(g, 0);
        g->deferred.len = 0;
        LLVMTypeRef ret = LLVMGetReturnType(LLVMGlobalGetValueType(g->current_fn));
        if (LLVMGetTypeKind(ret) == LLVMVoidTypeKind) LLVMBuildRetVoid(g->b);
        else if (grove_llvm_is_entry_main(fn) && fn->type && fn->type->kind == TYPE_UNIT) LLVMBuildRet(g->b, grove_llvm_zero_i32(g));
        else LLVMBuildRet(g->b, grove_llvm_zero_value(g, g->current_return_type, ret));
    }

    if (g->emission_stack.len) g->emission_stack.len--;
    fs->emitting = false;
    fs->emitted = !g->c->had_error;
    if (fs->emitted) grove_llvm_emit_c_export_wrapper(g, fs);

    g->current_fn = saved_fn;
    g->current_return_type = saved_return_type;
    g->locals = saved_locals;
    g->frame_locals = saved_frame_locals;
    g->deferred = saved_deferred;
    g->loops = saved_loops;
    g->subst_decl = saved_subst_decl;
    g->subst_actual = saved_subst_actual;
    if (saved_block) LLVMPositionBuilderAtEnd(g->b, saved_block);
}

void grove_llvm_emit_function(Gen *g, GroveAst *fn) {
    if (!fn || grove_llvm_fn_is_macro_declaration(fn)) return;
    FnSym *fs = grove_llvm_sym_for_node_actual(g, fn, NULL);
    if (!fs) {
        grove_llvm_declare_function_actual(g, fn, NULL);
        fs = grove_llvm_sym_for_node_actual(g, fn, NULL);
    }
    grove_llvm_emit_function_sym(g, fs);
}

bool grove_llvm_emit_reachable_functions(Gen *g) {
    /* A real FIFO worklist: each concrete FnSym is scheduled exactly once when
       it is created. Calls discovered while emitting a body append new work;
       no pass rescans a collection that it is itself mutating. */
    while (g->pending_head < g->pending_functions.len && !g->c->had_error) {
        FnSym *fs = g->pending_functions.items[g->pending_head++];
        if (!fs || !fs->node) continue;
        fs->queued = false;
        if (fs->node->is_extern && !fs->node->a) continue;
        GroveStr intr = {0};
        if (grove_llvm_has_attr_intrinsic(fs->node, &intr)) continue;
        if (!fs->emitted) grove_llvm_emit_function_sym(g, fs);
    }
    if (g->c->had_error) return false;
    for (size_t i = 0; i < g->functions.len; ++i) {
        FnSym *fs = g->functions.items[i];
        if (!fs || !fs->node || fs->node->is_extern) continue;
        GroveStr intr = {0};
        if (grove_llvm_has_attr_intrinsic(fs->node, &intr)) continue;
        if (!fs->emitted) {
            grove_diag(g->c, GROVE_DIAG_ERROR, "E526", fs->node->span,
                      "the backend could not complete a concrete reachable function instance",
                      "unemitted reachable function '%.*s'; this is a codegen pipeline bug",
                      (int)fs->name.len, fs->name.data);
            return false;
        }
    }
    return true;
}
