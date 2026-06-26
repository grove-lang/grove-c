#include "llvm_internal.h"

static bool grove_llvm_primitive_kind_from_name(GroveStr name, GroveTypeKind *out) {
    if (grove_str_eq_c(name, "Bool")) { *out = TYPE_BOOL; return true; }
    if (grove_str_eq_c(name, "I8")) { *out = TYPE_I8; return true; }
    if (grove_str_eq_c(name, "I16")) { *out = TYPE_I16; return true; }
    if (grove_str_eq_c(name, "I32")) { *out = TYPE_I32; return true; }
    if (grove_str_eq_c(name, "I64")) { *out = TYPE_I64; return true; }
    if (grove_str_eq_c(name, "I128")) { *out = TYPE_I128; return true; }
    if (grove_str_eq_c(name, "U8")) { *out = TYPE_U8; return true; }
    if (grove_str_eq_c(name, "U16")) { *out = TYPE_U16; return true; }
    if (grove_str_eq_c(name, "U32")) { *out = TYPE_U32; return true; }
    if (grove_str_eq_c(name, "U64")) { *out = TYPE_U64; return true; }
    if (grove_str_eq_c(name, "U128")) { *out = TYPE_U128; return true; }
    if (grove_str_eq_c(name, "USize")) { *out = TYPE_USIZE; return true; }
    if (grove_str_eq_c(name, "F8")) { *out = TYPE_F8; return true; }
    if (grove_str_eq_c(name, "F16")) { *out = TYPE_F16; return true; }
    if (grove_str_eq_c(name, "F32")) { *out = TYPE_F32; return true; }
    if (grove_str_eq_c(name, "F64")) { *out = TYPE_F64; return true; }
    if (grove_str_eq_c(name, "F128")) { *out = TYPE_F128; return true; }
    return false;
}

GroveType *grove_llvm_make_named_type(Gen *g, const char *name) {
    GroveType *t = grove_type(g->c, TYPE_NAMED, (GroveSpan){0});
    t->name.data = name;
    t->name.len = strlen(name);
    return t;
}

GroveAst *grove_llvm_find_struct_decl(Gen *g, GroveStr name) {
    for (size_t mi = 0; mi < g->c->modules.len; ++mi) {
        GroveAst *m = g->c->modules.items[mi];
        for (size_t i = 0; i < m->children.len; ++i) {
            GroveAst *n = m->children.items[i];
            if ((n->kind == AST_STRUCT || n->kind == AST_DATA) && grove_str_eq(n->name, name)) return n;
        }
    }
    return NULL;
}

GroveAst *grove_llvm_find_enum_decl_backend(Gen *g, GroveStr name) {
    for (size_t mi = 0; mi < g->c->modules.len; ++mi) {
        GroveAst *m = g->c->modules.items[mi];
        for (size_t i = 0; i < m->children.len; ++i) {
            GroveAst *n = m->children.items[i];
            if (n->kind == AST_ENUM && grove_str_eq(n->name, name)) return n;
        }
    }
    return NULL;
}

GroveAst *grove_llvm_find_type_decl_backend(Gen *g, GroveStr name) {
    GroveAst *st = grove_llvm_find_struct_decl(g, name);
    if (st) return st;
    return grove_llvm_find_enum_decl_backend(g, name);
}

GroveAst *grove_llvm_find_enum_variant_backend(Gen *g, GroveAst *en, GroveStr variant) {
    for (size_t i = 0; en && i < en->children.len; ++i) {
        GroveAst *v = en->children.items[i];
        if (v->kind == AST_VARIANT && grove_str_eq(v->name, variant)) return v;
    }
    return NULL;
}

unsigned grove_llvm_enum_variant_index_backend(GroveAst *en, GroveAst *variant) {
    unsigned idx = 0;
    for (size_t i = 0; en && i < en->children.len; ++i) {
        GroveAst *v = en->children.items[i];
        if (v->kind != AST_VARIANT) continue;
        if (v == variant) return idx;
        idx++;
    }
    return 0;
}

bool grove_llvm_enum_payload_is_unit(GroveAst *variant) {
    if (!variant || variant->children.len != 1) return false;
    GroveAst *p = variant->children.items[0];
    return p && p->kind == AST_PARAM && p->type && p->type->kind == TYPE_UNIT;
}

bool grove_llvm_concrete_type_is_unit(GroveType *t) {
    return !t || t->kind == TYPE_UNIT;
}

unsigned grove_llvm_enum_variant_payload_count(GroveAst *variant) {
    if (!variant || grove_llvm_enum_payload_is_unit(variant)) return 0;
    unsigned n = 0;
    for (size_t i = 0; i < variant->children.len; ++i) {
        GroveAst *p = variant->children.items[i];
        if (p->kind == AST_PARAM) n++;
    }
    return n;
}

unsigned grove_llvm_enum_variant_payload_count_actual(Gen *g, GroveAst *en, GroveType *actual, GroveAst *variant) {
    if (!variant) return 0;
    unsigned n = 0;
    for (size_t i = 0; i < variant->children.len; ++i) {
        GroveAst *p = variant->children.items[i];
        if (!p || p->kind != AST_PARAM) continue;
        GroveType *pt = grove_llvm_subst_type_for_decl(g, en, actual, p->type);
        if (!grove_llvm_concrete_type_is_unit(pt)) n++;
    }
    return n;
}

unsigned grove_llvm_enum_payload_field_offset(GroveAst *en, GroveAst *variant, unsigned payload_index) {
    unsigned off = 1;
    for (size_t i = 0; en && i < en->children.len; ++i) {
        GroveAst *v = en->children.items[i];
        if (v->kind != AST_VARIANT) continue;
        if (v == variant) return off + payload_index;
        off += grove_llvm_enum_variant_payload_count(v);
    }
    return off + payload_index;
}

unsigned grove_llvm_enum_payload_field_offset_actual(Gen *g, GroveAst *en, GroveType *actual, GroveAst *variant, unsigned concrete_payload_index) {
    unsigned off = 1;
    for (size_t i = 0; en && i < en->children.len; ++i) {
        GroveAst *v = en->children.items[i];
        if (v->kind != AST_VARIANT) continue;
        if (v == variant) return off + concrete_payload_index;
        off += grove_llvm_enum_variant_payload_count_actual(g, en, actual, v);
    }
    return off + concrete_payload_index;
}

bool grove_llvm_is_value_param(GroveAst *p) {
    /* Generic parameters are also stored as AST_PARAM nodes and may carry a
       constraint type (`fun f<T: Integer>(...)`). They are compile-time type
       parameters, not ABI/runtime parameters.  Keep this predicate in lockstep
       with sema's is_value_param_node() so constrained generic extension
       methods such as `x.to_string()` do not grow a phantom first argument in
       LLVM. */
    return p && p->kind == AST_PARAM && !p->is_const && !p->macro && !p->is_capture &&
           (p->type || grove_str_eq_c(p->name, "self"));
}

size_t grove_llvm_function_value_param_count(GroveAst *fn) {
    size_t n = 0;
    for (size_t i = 0; i < fn->children.len; ++i) if (grove_llvm_is_value_param(fn->children.items[i])) n++;
    return n;
}

GroveAst *grove_llvm_function_value_param_at(GroveAst *fn, size_t index) {
    size_t n = 0;
    for (size_t i = 0; i < fn->children.len; ++i) {
        GroveAst *p = fn->children.items[i];
        if (!grove_llvm_is_value_param(p)) continue;
        if (n == index) return p;
        n++;
    }
    return NULL;
}

GroveType *grove_llvm_backend_named_receiver_type(Gen *g, GroveAst *fn, GroveAst *param) {
    if (!g || !fn || !fn->extra.data) return NULL;
    GroveAst *decl = fn->receiver_decl ? fn->receiver_decl : grove_llvm_find_struct_decl(g, fn->extra);
    if (!decl) decl = grove_llvm_find_enum_decl_backend(g, fn->extra);
    size_t recv_gcount = decl ? grove_llvm_generic_param_count_backend(decl) : 0;
    GroveTypeKind primitive_kind = TYPE_INVALID;
    bool primitive_receiver = recv_gcount == 0 && grove_llvm_primitive_kind_from_name(fn->extra, &primitive_kind);
    GroveType *self_ty = grove_type(g->c, primitive_receiver ? primitive_kind : (recv_gcount ? TYPE_GENERIC : TYPE_NAMED), param ? param->span : fn->span);
    self_ty->name = fn->extra;
    self_ty->decl = decl;
    for (size_t gi = 0; gi < recv_gcount; ++gi) {
        GroveAst *gp = grove_llvm_generic_param_at_backend(fn, gi);
        if (!gp) break;
        GroveType *gt = grove_type(g->c, TYPE_NAMED, gp->span);
        gt->name = gp->name;
        grove_vec_push(&self_ty->args, gt);
    }
    return self_ty;
}

void grove_llvm_ensure_backend_implicit_method_param_types(Gen *g, GroveAst *fn) {
    if (!g || !fn || fn->kind != AST_FUNCTION || !fn->extra.data) return;

    GroveAst *self_param = NULL;
    for (size_t i = 0; i < fn->children.len; ++i) {
        GroveAst *p = fn->children.items[i];
        if (p && p->kind == AST_PARAM && !p->is_const && !p->macro && grove_str_eq_c(p->name, "self")) {
            self_param = p;
            break;
        }
    }
    if (self_param && !self_param->type) self_param->type = grove_llvm_backend_named_receiver_type(g, fn, self_param);

    if (grove_llvm_is_operator_method_name_backend(fn->name)) {
        GroveType *rhs_ty = self_param ? self_param->type : NULL;
        for (size_t i = 0; i < fn->children.len; ++i) {
            GroveAst *p = fn->children.items[i];
            if (p && p->kind == AST_PARAM && !p->is_const && !p->macro && grove_str_eq_c(p->name, "rhs") && !p->type) {
                p->type = rhs_ty ? rhs_ty : grove_llvm_backend_named_receiver_type(g, fn, p);
            }
        }
    }
}

GroveType *grove_llvm_param_concrete_type(Gen *g, GroveAst *fn, GroveType *actual, GroveAst *p) {
    return p ? grove_llvm_subst_type_for_decl(g, fn, actual, p->type) : NULL;
}

LLVMTypeRef grove_llvm_param_abi_type(Gen *g, GroveAst *fn, GroveType *actual, GroveAst *p) {
    if (p && p->flag) return LLVMPointerTypeInContext(g->ctx, 0);
    return grove_llvm_llvm_type(g, grove_llvm_param_concrete_type(g, fn, actual, p));
}

StructSym *grove_llvm_find_struct_sym(Gen *g, GroveStr key) {
    for (size_t i = 0; i < g->structs.len; ++i) {
        StructSym *s = g->structs.items[i];
        if (grove_str_eq(s->name, key)) return s;
    }
    return NULL;
}

GroveStr grove_llvm_aggregate_key_for_type(Gen *g, GroveType *t) {
    char buf[1024];
    size_t n = (size_t)snprintf(buf, sizeof(buf), "%.*s", (int)t->name.len, t->name.data);
    /* A local `struct z` is a new nominal type each time it is declared. */
    if (t->decl && t->decl->is_local && n < sizeof(buf))
        n += (size_t)snprintf(buf + n, sizeof(buf) - n, "$L%llu",
                              (unsigned long long)t->decl->local_id);
    for (size_t i = 0; i < t->args.len; ++i) grove_llvm_append_type_sig(buf, sizeof(buf), t->args.items[i]);
    GroveStr out = { grove_arena_strndup(&g->c->arena, buf, strlen(buf)), strlen(buf) };
    return out;
}

StructSym *grove_llvm_get_type_sym(Gen *g, GroveType *t) {
    if (!t || (t->kind != TYPE_NAMED && t->kind != TYPE_GENERIC)) return NULL;
    GroveAst *decl = t->decl ? t->decl : grove_llvm_find_type_decl_backend(g, t->name);
    if (!decl) return NULL;
    GroveStr key = grove_llvm_aggregate_key_for_type(g, t);
    StructSym *sym = grove_llvm_find_struct_sym(g, key);
    if (sym) return sym;

    sym = grove_arena_alloc(&g->c->arena, sizeof(StructSym), _Alignof(StructSym));
    sym->name = key;
    sym->node = decl;
    sym->actual = t;
    char nm[1200];
    snprintf(nm, sizeof(nm), "V.%.*s", (int)key.len, key.data);
    sym->type = LLVMStructCreateNamed(g->ctx, nm);
    grove_vec_push(&g->structs, sym);
    return sym;
}

void grove_llvm_ensure_struct_body(Gen *g, StructSym *sym) {
    if (!sym || sym->body_ready) return;
    sym->body_ready = true;
    if (sym->node->kind == AST_ENUM) {
        size_t count = 1;
        for (size_t i = 0; i < sym->node->children.len; ++i) {
            GroveAst *v = sym->node->children.items[i];
            if (v->kind == AST_VARIANT) count += grove_llvm_enum_variant_payload_count_actual(g, sym->node, sym->actual, v);
        }
        LLVMTypeRef *fields = count ? malloc(sizeof(LLVMTypeRef) * count) : NULL;
        size_t j = 0;
        fields[j++] = LLVMInt32TypeInContext(g->ctx);
        for (size_t i = 0; i < sym->node->children.len; ++i) {
            GroveAst *v = sym->node->children.items[i];
            if (v->kind != AST_VARIANT) continue;
            for (size_t k = 0; k < v->children.len; ++k) {
                GroveAst *p = v->children.items[k];
                if (p->kind != AST_PARAM) continue;
                GroveType *pt = grove_llvm_subst_type_for_decl(g, sym->node, sym->actual, p->type);
                if (grove_llvm_concrete_type_is_unit(pt)) continue;
                fields[j++] = grove_llvm_llvm_type(g, pt);
            }
        }
        LLVMStructSetBody(sym->type, fields, (unsigned)count, false);
        free(fields);
        return;
    }

    size_t count = 0;
    for (size_t i = 0; i < sym->node->children.len; ++i) if (((GroveAst *)sym->node->children.items[i])->kind == AST_FIELD) count++;
    LLVMTypeRef *fields = count ? malloc(sizeof(LLVMTypeRef) * count) : NULL;
    size_t j = 0;
    for (size_t i = 0; i < sym->node->children.len; ++i) {
        GroveAst *f = sym->node->children.items[i];
        if (f->kind == AST_FIELD) {
            GroveType *ft = grove_llvm_subst_type_for_decl(g, sym->node, sym->actual, f->type);
            fields[j++] = grove_llvm_llvm_type(g, ft);
        }
    }
    LLVMStructSetBody(sym->type, fields, (unsigned)count, false);
    free(fields);
}


/* Lower transparent aliases through their declared representation. A type
 * declaration with exactly one non-generic alternative is an alias; a union
 * signature has no runtime representation and is never selected here. */
static GroveAst *grove_llvm_transparent_alias_decl(Gen *g, GroveType *type,
                                                    GroveAst **value_out) {
    if (value_out) *value_out = NULL;
    if (!g || !type || (type->kind != TYPE_NAMED && type->kind != TYPE_GENERIC)) return NULL;
    /* Type resolution attaches the declaration identity before backend
       emission. Do not recover it by spelling: identically named aliases in
       different modules must remain distinct runtime contracts. */
    GroveAst *decl = type->decl;
    if (!decl || decl->kind != AST_TYPE_SIGNATURE) return NULL;

    GroveAst *only = NULL;
    for (size_t i = 0; i < decl->children.len; ++i) {
        GroveAst *node = decl->children.items[i];
        if (!node || node->kind != AST_PARAM || node->is_const) continue;
        if (!node->type || only) return NULL;
        only = node;
    }
    if (!only) return NULL;
    if (value_out) *value_out = only;
    return decl;
}

static GroveType *grove_llvm_expand_transparent_alias(Gen *g, GroveType *type) {
    GroveAst *value = NULL;
    GroveAst *decl = grove_llvm_transparent_alias_decl(g, type, &value);
    return decl && value ? grove_llvm_subst_type_for_decl(g, decl, type, value->type) : type;
}

LLVMTypeRef grove_llvm_llvm_type(Gen *g, GroveType *t) {
    if (!t) return LLVMInt32TypeInContext(g->ctx);
    /* A transparent alias must use the same ABI representation as its
       declared target. This runs before type-kind dispatch so foreign calls,
       locals, returns and aggregates cannot disagree about layout. */
    GroveType *alias_target = grove_llvm_expand_transparent_alias(g, t);
    if (alias_target && alias_target != t && !grove_llvm_type_same(alias_target, t))
        return grove_llvm_llvm_type(g, alias_target);
    if (grove_llvm_type_mentions_current_generic(g, t)) {
        GroveType *st = grove_llvm_subst_type_current(g, t);
        if (st && !grove_llvm_type_same(st, t)) return grove_llvm_llvm_type(g, st);
    }
    if (g->subst_decl && g->subst_actual && (t->kind == TYPE_NAMED || t->kind == TYPE_GENERIC)) {
        if (grove_str_eq_c(t->name, "Self")) return grove_llvm_llvm_type(g, g->subst_actual);
        size_t idx = 0;
        if (grove_llvm_generic_param_index_backend(g->subst_decl, t->name, &idx) && idx < g->subst_actual->args.len)
            return grove_llvm_llvm_type(g, g->subst_actual->args.items[idx]);
    }
    switch (t->kind) {
        case TYPE_UNIT: return LLVMVoidTypeInContext(g->ctx);
        case TYPE_BOOL: return LLVMInt1TypeInContext(g->ctx);
        case TYPE_I8: case TYPE_U8: return LLVMInt8TypeInContext(g->ctx);
        case TYPE_I16: case TYPE_U16: return LLVMInt16TypeInContext(g->ctx);
        case TYPE_I32: case TYPE_U32: return LLVMInt32TypeInContext(g->ctx);
        case TYPE_I64: case TYPE_U64: case TYPE_USIZE: return LLVMInt64TypeInContext(g->ctx);
        case TYPE_I128: case TYPE_U128: return LLVMInt128TypeInContext(g->ctx);
        case TYPE_F16: return LLVMHalfTypeInContext(g->ctx);
        case TYPE_F32: return LLVMFloatTypeInContext(g->ctx);
        case TYPE_F64: return LLVMDoubleTypeInContext(g->ctx);
        case TYPE_F128: return LLVMFP128TypeInContext(g->ctx);
        case TYPE_POINTER: return LLVMPointerTypeInContext(g->ctx, 0);
        case TYPE_SLICE: {
            LLVMTypeRef fields[2] = { LLVMPointerTypeInContext(g->ctx, 0), LLVMInt64TypeInContext(g->ctx) };
            return LLVMStructTypeInContext(g->ctx, fields, 2, false);
        }
        case TYPE_ARRAY:
            return LLVMArrayType(grove_llvm_llvm_type(g, t->elem), (unsigned)t->length);
        case TYPE_TUPLE: {
            LLVMTypeRef *fields = t->args.len ? malloc(sizeof(LLVMTypeRef) * t->args.len) : NULL;
            for (size_t i = 0; i < t->args.len; ++i) fields[i] = grove_llvm_llvm_type(g, t->args.items[i]);
            LLVMTypeRef out = LLVMStructTypeInContext(g->ctx, fields, (unsigned)t->args.len, false);
            free(fields);
            return out;
        }
        case TYPE_FUNCTION: {
            LLVMTypeRef fields[2] = { LLVMPointerTypeInContext(g->ctx, 0), LLVMPointerTypeInContext(g->ctx, 0) };
            return LLVMStructTypeInContext(g->ctx, fields, 2, false);
        }
        case TYPE_NAMED:
        case TYPE_GENERIC: {
            StructSym *s = grove_llvm_get_type_sym(g, t);
            if (s) {
                grove_llvm_ensure_struct_body(g, s);
                return s->type;
            }
            return LLVMInt64TypeInContext(g->ctx);
        }
        case TYPE_INVALID:
        case TYPE_F8:
            return LLVMInt32TypeInContext(g->ctx);
    }
    return LLVMInt32TypeInContext(g->ctx);
}

int grove_llvm_struct_field_index(Gen *g, GroveType *base_type, GroveStr field, GroveType **field_type) {
    if (!base_type) return -1;
    if (base_type->kind == TYPE_SLICE) {
        if (grove_str_eq_c(field, "ptr")) { if (field_type) { GroveType *p = grove_type(g->c, TYPE_POINTER, (GroveSpan){0}); p->elem = base_type->elem; *field_type = p; } return 0; }
        if (grove_str_eq_c(field, "len")) { if (field_type) *field_type = grove_type(g->c, TYPE_USIZE, (GroveSpan){0}); return 1; }
        return -1;
    }
    if (base_type->kind != TYPE_NAMED && base_type->kind != TYPE_GENERIC) return -1;
    GroveAst *st = base_type->decl ? base_type->decl : grove_llvm_find_struct_decl(g, base_type->name);
    if (!st) return -1;
    int idx = 0;
    for (size_t i = 0; i < st->children.len; ++i) {
        GroveAst *f = st->children.items[i];
        if (f->kind != AST_FIELD) continue;
        if (grove_str_eq(f->name, field)) {
            if (field_type) *field_type = grove_llvm_subst_type_for_decl(g, st, base_type, f->type);
            return idx;
        }
        idx++;
    }
    return -1;
}

LLVMValueRef grove_llvm_zero_value(Gen *g, GroveType *bt, LLVMTypeRef ty) {
    LLVMTypeKind k = LLVMGetTypeKind(ty);
    if (k == LLVMVoidTypeKind) return NULL;
    if (k == LLVMIntegerTypeKind) return LLVMConstInt(ty, 0, false);
    if (k == LLVMPointerTypeKind) return LLVMConstPointerNull(ty);
    if (k == LLVMFloatTypeKind || k == LLVMDoubleTypeKind || k == LLVMHalfTypeKind || k == LLVMFP128TypeKind) return LLVMConstReal(ty, 0.0);
    if (k == LLVMStructTypeKind || k == LLVMArrayTypeKind) return LLVMGetUndef(ty);
    (void)g;
    (void)bt;
    return LLVMConstNull(ty);
}

void grove_llvm_append_type_sig(char *buf, size_t cap, GroveType *t) {
    size_t n = strlen(buf);
    if (!t) { snprintf(buf + n, cap - n, "_x"); return; }
    switch (t->kind) {
        case TYPE_UNIT: snprintf(buf + n, cap - n, "_unit"); break;
        case TYPE_BOOL: snprintf(buf + n, cap - n, "_bool"); break;
        case TYPE_I8: snprintf(buf + n, cap - n, "_i8"); break;
        case TYPE_I16: snprintf(buf + n, cap - n, "_i16"); break;
        case TYPE_I32: snprintf(buf + n, cap - n, "_i32"); break;
        case TYPE_I64: snprintf(buf + n, cap - n, "_i64"); break;
        case TYPE_I128: snprintf(buf + n, cap - n, "_i128"); break;
        case TYPE_U8: snprintf(buf + n, cap - n, "_u8"); break;
        case TYPE_U16: snprintf(buf + n, cap - n, "_u16"); break;
        case TYPE_U32: snprintf(buf + n, cap - n, "_u32"); break;
        case TYPE_U64: snprintf(buf + n, cap - n, "_u64"); break;
        case TYPE_U128: snprintf(buf + n, cap - n, "_u128"); break;
        case TYPE_USIZE: snprintf(buf + n, cap - n, "_usize"); break;
        case TYPE_F8: snprintf(buf + n, cap - n, "_f8"); break;
        case TYPE_F16: snprintf(buf + n, cap - n, "_f16"); break;
        case TYPE_F32: snprintf(buf + n, cap - n, "_f32"); break;
        case TYPE_F64: snprintf(buf + n, cap - n, "_f64"); break;
        case TYPE_F128: snprintf(buf + n, cap - n, "_f128"); break;
        case TYPE_POINTER: snprintf(buf + n, cap - n, "_ptr"); grove_llvm_append_type_sig(buf, cap, t->elem); break;
        case TYPE_SLICE: snprintf(buf + n, cap - n, "_slice"); grove_llvm_append_type_sig(buf, cap, t->elem); break;
        case TYPE_ARRAY:
            snprintf(buf + n, cap - n, "_array%llu", (unsigned long long)t->length);
            grove_llvm_append_type_sig(buf, cap, t->elem);
            break;
        case TYPE_TUPLE:
            snprintf(buf + n, cap - n, "_tuple%zu", t->args.len);
            for (size_t i = 0; i < t->args.len; ++i) grove_llvm_append_type_sig(buf, cap, t->args.items[i]);
            break;
        case TYPE_FUNCTION:
            snprintf(buf + n, cap - n, "_fn");
            for (size_t i = 0; i < t->args.len; ++i) grove_llvm_append_type_sig(buf, cap, t->args.items[i]);
            grove_llvm_append_type_sig(buf, cap, t->elem);
            break;
        case TYPE_NAMED:
        case TYPE_GENERIC:
            snprintf(buf + n, cap - n, "_%.*s", (int)t->name.len, t->name.data);
            for (size_t i = 0; i < t->args.len; ++i) grove_llvm_append_type_sig(buf, cap, t->args.items[i]);
            break;
        default: snprintf(buf + n, cap - n, "_invalid"); break;
    }
}
