#ifndef GROVE_BACKEND_LLVM_INTERNAL_H
#define GROVE_BACKEND_LLVM_INTERNAL_H

#include <grove/backend/backend.h>
#include <grove/diag/diag.h>
#include <grove/driver/session.h>
#include <grove/ir/ir.h>
#include <grove/sema/type.h>
#include <grove/support/arena.h>
#include <grove/support/path.h>
#include <grove/support/process.h>
#include <grove/support/str.h>
#include <grove/support/vec.h>
#include <grove/toolchain/target.h>

#include <llvm-c/Analysis.h>
#include <llvm-c/Core.h>
#include <llvm-c/Target.h>
#include <llvm-c/TargetMachine.h>
#include <llvm-c/Transforms/PassBuilder.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct Local {
    GroveStr name;
    LLVMValueRef ptr;
    LLVMTypeRef type;
    GroveType *grove_type;
    GroveAst *decl;
    bool immutable;
} Local;

typedef struct FnSym {
    GroveStr name;
    GroveStr recv;
    LLVMValueRef value;
    GroveAst *node;
    bool emitted;
    bool emitting;
    bool c_wrapper_emitted;
    bool queued;
    GroveType *actual;
    struct FnSym *discovered_from;
} FnSym;

typedef struct StructSym {
    GroveStr name;
    GroveAst *node;
    LLVMTypeRef type;
    bool body_ready;
    GroveType *actual;
} StructSym;

typedef struct GroveLoopTarget {
    LLVMBasicBlockRef break_block;
    LLVMBasicBlockRef continue_block;
} GroveLoopTarget;

typedef struct Gen {
    GroveCompiler *c;
    LLVMContextRef ctx;
    LLVMModuleRef mod;
    LLVMBuilderRef b;
    LLVMTargetMachineRef tm;
    GroveTargetSpec target;
    const char *target_triple;
    bool triple_needs_free;
    /* `locals` is lexical visibility; `frame_locals` is the complete set of
       declaration-backed storages materialized in the active LLVM function.
       They intentionally differ: a source expression can retain a resolved
       declaration through macro lowering after lexical bookkeeping leaves a
       nested block, but it must never see a storage from another function. */
    GroveVec locals;
    GroveVec frame_locals;
    /* Active deferred statements for the current generated function. */
    GroveVec deferred;
    /* Nesting stack for source-level break/continue. */
    GroveVec loops;
    GroveVec function_decls;
    GroveVec functions;
    GroveVec pending_functions;
    GroveVec emission_stack;
    /* Global const expressions are substituted at their use sites. This stack
       protects lowering from recursive initializer graphs without imposing a
       source-level whitelist of valid constant APIs. */
    GroveVec const_emission_stack;
    size_t pending_head;
    GroveVec structs;
    LLVMValueRef current_fn;
    GroveType *current_return_type;
    GroveAst *subst_decl;
    GroveType *subst_actual;
} Gen;

typedef enum BackendCtStatus {
    BACKEND_CT_OK,
    BACKEND_CT_DEFERRED,
    BACKEND_CT_INVALID,
} BackendCtStatus;

typedef enum BackendCtKind {
    BACKEND_CT_BOOL,
    BACKEND_CT_INT,
    BACKEND_CT_FLOAT,
    BACKEND_CT_STRING,
} BackendCtKind;

typedef struct BackendCtValue {
    BackendCtKind kind;
    bool boolean;
    int64_t integer;
    double floating;
    GroveStr string;
} BackendCtValue;

bool grove_llvm_type_is_numeric(GroveType *t);
bool grove_llvm_type_is_integer(GroveType *t);
bool grove_llvm_type_is_unsigned_integer(GroveType *t);
bool grove_llvm_type_is_float(GroveType *t);
bool grove_llvm_type_is_named(GroveType *t, const char *name);
bool grove_llvm_type_is_slice_u8(GroveType *t);
bool grove_llvm_type_is_pointer_u8(GroveType *t);
GroveType *grove_llvm_make_pointer_u8(Gen *g, GroveSpan span);
GroveType *grove_llvm_make_slice_u8(Gen *g, GroveSpan span);
bool grove_llvm_type_is_slice_equality_pair(GroveType *a, GroveType *b);
bool grove_llvm_type_same(GroveType *a, GroveType *b);
bool grove_llvm_is_generic_param_node_backend(GroveAst *p);
size_t grove_llvm_generic_param_count_backend(GroveAst *decl);
GroveAst *grove_llvm_generic_param_at_backend(GroveAst *decl, size_t index);
bool grove_llvm_generic_param_index_backend(GroveAst *decl, GroveStr name, size_t *out);
GroveType *grove_llvm_subst_type_for_decl(Gen *g, GroveAst *decl, GroveType *actual, GroveType *t);
GroveType *grove_llvm_subst_type_current(Gen *g, GroveType *t);
bool grove_llvm_type_mentions_current_generic(Gen *g, GroveType *t);
BackendCtStatus grove_llvm_backend_eval_comptime_sizeof_type(Gen *g, GroveType *t, int64_t *out);
BackendCtStatus grove_llvm_backend_eval_comptime_cast(Gen *g, GroveAst *e, BackendCtValue in, BackendCtValue *out);
BackendCtStatus grove_llvm_backend_eval_comptime_numeric(GroveAst *e, BackendCtValue a, BackendCtValue b, BackendCtValue *out);
BackendCtStatus grove_llvm_backend_eval_comptime_value(Gen *g, GroveAst *e, BackendCtValue *out);
bool grove_llvm_backend_eval_comptime_bool(Gen *g, GroveAst *e, bool *out);
GroveAst *grove_llvm_backend_select_comptime_branch(Gen *g, GroveAst *e);
GroveType *grove_llvm_make_actual_from_bindings(Gen *g, GroveAst *decl, GroveType **binds, bool *bound, size_t n, GroveSpan span);
bool grove_llvm_bind_type_backend(GroveType **binds, bool *bound, size_t n, size_t idx, GroveType *actual);
bool grove_llvm_unify_type_backend(Gen *g, GroveAst *decl, GroveType **binds, bool *bound, size_t n, GroveType *pattern, GroveType *actual);
bool grove_llvm_seed_from_actual_type_backend(Gen *g, GroveAst *decl, GroveType **binds, bool *bound, size_t n, GroveType *actual);
bool grove_llvm_seed_unbound_from_actual_type_backend(Gen *g, GroveAst *decl, GroveType **binds, bool *bound, size_t n, GroveType *actual);
GroveType *grove_llvm_make_named_type(Gen *g, const char *name);
GroveAst *grove_llvm_find_struct_decl(Gen *g, GroveStr name);
GroveAst *grove_llvm_find_enum_decl_backend(Gen *g, GroveStr name);
GroveAst *grove_llvm_find_type_decl_backend(Gen *g, GroveStr name);
GroveAst *grove_llvm_find_enum_variant_backend(Gen *g, GroveAst *en, GroveStr variant);
unsigned grove_llvm_enum_variant_index_backend(GroveAst *en, GroveAst *variant);
bool grove_llvm_enum_payload_is_unit(GroveAst *variant);
bool grove_llvm_concrete_type_is_unit(GroveType *t);
unsigned grove_llvm_enum_variant_payload_count(GroveAst *variant);
unsigned grove_llvm_enum_variant_payload_count_actual(Gen *g, GroveAst *en, GroveType *actual, GroveAst *variant);
unsigned grove_llvm_enum_payload_field_offset(GroveAst *en, GroveAst *variant, unsigned payload_index);
unsigned grove_llvm_enum_payload_field_offset_actual(Gen *g, GroveAst *en, GroveType *actual, GroveAst *variant, unsigned concrete_payload_index);
bool grove_llvm_is_value_param(GroveAst *p);
size_t grove_llvm_function_value_param_count(GroveAst *fn);
GroveAst *grove_llvm_function_value_param_at(GroveAst *fn, size_t index);
GroveType *grove_llvm_backend_named_receiver_type(Gen *g, GroveAst *fn, GroveAst *param);
void grove_llvm_ensure_backend_implicit_method_param_types(Gen *g, GroveAst *fn);
GroveType *grove_llvm_param_concrete_type(Gen *g, GroveAst *fn, GroveType *actual, GroveAst *p);
LLVMTypeRef grove_llvm_param_abi_type(Gen *g, GroveAst *fn, GroveType *actual, GroveAst *p);
StructSym *grove_llvm_find_struct_sym(Gen *g, GroveStr key);
GroveStr grove_llvm_aggregate_key_for_type(Gen *g, GroveType *t);
StructSym *grove_llvm_get_type_sym(Gen *g, GroveType *t);
void grove_llvm_ensure_struct_body(Gen *g, StructSym *sym);
LLVMTypeRef grove_llvm_llvm_type(Gen *g, GroveType *t);
int grove_llvm_struct_field_index(Gen *g, GroveType *base_type, GroveStr field, GroveType **field_type);
LLVMValueRef grove_llvm_zero_value(Gen *g, GroveType *bt, LLVMTypeRef ty);
void grove_llvm_append_type_sig(char *buf, size_t cap, GroveType *t);
bool grove_llvm_is_operator_method_name_backend(GroveStr name);
void grove_llvm_append_encoded_symbol(char *buf, size_t cap, GroveStr s);
GroveAst *grove_llvm_find_attr(GroveAst *decl, const char *name);
bool grove_llvm_ast_abi_is_c(GroveAst *fn);
bool grove_llvm_ast_abi_is_grove(GroveAst *fn);
uint64_t grove_llvm_internal_module_id(GroveAst *fn);
char *grove_llvm_mangle(Gen *g, GroveAst *fn);
Local *grove_llvm_find_local(Gen *g, GroveStr name);
void grove_llvm_bind_local(Gen *g, Local *local);
Local *grove_llvm_find_local_for_use(Gen *g, GroveAst *use);
bool grove_llvm_fn_is_macro_declaration(GroveAst *fn);
bool grove_llvm_is_entry_main(GroveAst *fn);
LLVMTypeRef grove_llvm_function_return_llvm_type(Gen *g, GroveAst *fn);
LLVMValueRef grove_llvm_zero_i32(Gen *g);
bool grove_llvm_has_attr_intrinsic(GroveAst *fn, GroveStr *name);
bool grove_llvm_function_decl_registered(Gen *g, GroveAst *fn);
void grove_llvm_register_function_decl(Gen *g, GroveAst *fn);
bool grove_llvm_type_contains_exact(GroveType *container, GroveType *needle);
bool grove_llvm_specialization_strictly_grows(GroveType *next, GroveType *previous);
FnSym *grove_llvm_current_emitting_instance(Gen *g);
bool grove_llvm_reject_nonconvergent_specialization(Gen *g, GroveAst *fn, GroveType *actual);
bool grove_llvm_type_mentions_decl_generic(GroveAst *decl, GroveType *t);
bool grove_llvm_actual_is_concrete_for_decl(GroveAst *fn, GroveType *actual);
FnSym *grove_llvm_add_function_sym(Gen *g, GroveAst *fn, GroveType *actual, LLVMValueRef value);
bool grove_llvm_type_same_exact(GroveType *a, GroveType *b);
bool grove_llvm_function_actual_same(GroveType *a, GroveType *b);
FnSym *grove_llvm_sym_for_node_actual(Gen *g, GroveAst *fn, GroveType *actual);
LLVMValueRef grove_llvm_declare_function_actual(Gen *g, GroveAst *fn, GroveType *actual);
GroveStr grove_llvm_recv_name_from_static_base(GroveAst *base);
GroveStr grove_llvm_call_public_name(GroveAst *call);
GroveType *grove_llvm_static_base_type_backend(Gen *g, GroveAst *base);
GroveType *grove_llvm_explicit_call_generic_args_on_call_backend(GroveAst *call);
GroveType *grove_llvm_explicit_receiver_generic_args_on_call_backend(GroveAst *call);
GroveType *grove_llvm_call_specialization_actual(Gen *g, GroveAst *call, GroveAst *fn);
int grove_llvm_arg_match_score(GroveType *arg, GroveAst *arg_ast, GroveType *param);
/* Trait method selection after monomorphization is centralized here.
   Source overload resolution remains semantic; this is only the deferred
   concrete selection for an already-resolved AST_TRAIT_METHOD requirement. */
GroveAst *grove_llvm_select_concrete_trait_method(Gen *g, GroveAst *callsite,
                                                   GroveType *receiver, GroveStr method_name);
FnSym *grove_llvm_find_fn_for_call(Gen *g, GroveAst *call);
GroveType *grove_llvm_expr_type(Gen *g, GroveAst *e);
bool grove_llvm_llvm_type_is_floatish(LLVMTypeRef ty);
LLVMValueRef grove_llvm_cast_value_typed(Gen *g, LLVMValueRef v, GroveType *src_bt, LLVMTypeRef dst, GroveType *dst_bt, const char *name);
LLVMValueRef grove_llvm_cast_value(Gen *g, LLVMValueRef v, LLVMTypeRef dst, const char *name);
LLVMValueRef grove_llvm_emit_index_address(Gen *g, GroveAst *e, GroveType **elem_out);
LLVMValueRef grove_llvm_emit_lvalue(Gen *g, GroveAst *e);
LLVMValueRef grove_llvm_emit_string_storage_ptr(Gen *g, GroveAst *e);
LLVMValueRef grove_llvm_emit_string_as(Gen *g, GroveAst *e, GroveType *dst);
bool grove_llvm_llvm_is_int(LLVMTypeRef t);
bool grove_llvm_llvm_is_float(LLVMTypeRef t);
unsigned grove_llvm_llvm_float_rank(LLVMTypeRef t);
LLVMTypeRef grove_llvm_wider_numeric_type(Gen *g, LLVMTypeRef a, LLVMTypeRef b);
LLVMValueRef grove_llvm_numeric_cast_typed(Gen *g, LLVMValueRef v, GroveType *src_bt, LLVMTypeRef dst, GroveType *dst_bt, const char *name);
LLVMValueRef grove_llvm_emit_operator_method_binary(Gen *g, GroveAst *e);
GroveStr grove_llvm_backend_type_display(Gen *g, GroveType *t);
LLVMValueRef grove_llvm_emit_binary(Gen *g, GroveAst *e);
LLVMValueRef grove_llvm_emit_slice_equality(Gen *g, LLVMValueRef a, LLVMValueRef b, GroveType *slice_ty, bool negate, GroveSpan span);
LLVMValueRef grove_llvm_declare_libc(Gen *g, const char *name, LLVMTypeRef ret, LLVMTypeRef *args, unsigned argc);
LLVMValueRef grove_llvm_emit_memory_intrinsic_call(Gen *g, GroveStr intr, GroveAst *call);
LLVMValueRef grove_llvm_emit_intrinsic_call(Gen *g, GroveStr intr, GroveAst *call, FnSym *fn);
LLVMValueRef grove_llvm_emit_aggregate_recurse(Gen *g, GroveAst *call, GroveAst *method);
LLVMValueRef grove_llvm_emit_struct_literal(Gen *g, GroveAst *e);
bool grove_llvm_call_enum_parts_backend(Gen *g, GroveAst *e, GroveAst **out_en, GroveAst **out_variant, GroveType **out_base);
LLVMValueRef grove_llvm_emit_enum_constructor_as(Gen *g, GroveAst *e, GroveType *expected);
LLVMValueRef grove_llvm_emit_enum_constructor(Gen *g, GroveAst *e);
LLVMValueRef grove_llvm_emit_c_vararg_expr(Gen *g, GroveAst *arg);
bool grove_llvm_is_local_compile_item(GroveAst *item);
void grove_llvm_emit_local_block_declarations(Gen *g, GroveAst *block);
LLVMValueRef grove_llvm_emit_block_value(Gen *g, GroveAst *block, GroveType *expected);
LLVMValueRef grove_llvm_emit_if_expr(Gen *g, GroveAst *e);
LLVMValueRef grove_llvm_emit_ternary_expr(Gen *g, GroveAst *e);
LLVMValueRef grove_llvm_emit_try_expr(Gen *g, GroveAst *e);
LLVMValueRef grove_llvm_emit_comptime_if_expr(Gen *g, GroveAst *e);
LLVMTypeRef grove_llvm_unit_call_type(Gen *g, GroveType *ft);
LLVMValueRef grove_llvm_emit_unit_call(Gen *g, GroveAst *e, GroveType *ft);
GroveStr grove_llvm_local_function_storage_name(Gen *g, GroveAst *fn);
Local *grove_llvm_ensure_local_function_slot(Gen *g, GroveAst *fn);
void grove_llvm_emit_local_function_init(Gen *g, GroveAst *fn);
LLVMValueRef grove_llvm_emit_local_function_call(Gen *g, GroveAst *call, GroveAst *fn);
LLVMValueRef grove_llvm_emit_unit_fn(Gen *g, GroveAst *e);
LLVMValueRef grove_llvm_emit_call(Gen *g, GroveAst *e);
LLVMValueRef grove_llvm_emit_expr(Gen *g, GroveAst *e);
LLVMValueRef grove_llvm_emit_expr_expected(Gen *g, GroveAst *e, GroveType *expected);
GroveAst *grove_llvm_match_arm_variant(Gen *g, GroveType *match_ty, GroveAst *arm);
bool grove_llvm_match_arm_is_wildcard(GroveAst *arm);
void grove_llvm_emit_match_arm_body(Gen *g, GroveAst *arm, LLVMValueRef matched, GroveType *match_ty);
LLVMValueRef grove_llvm_emit_numeric_match_cond(Gen *g, GroveAst *pat, LLVMValueRef matched, GroveType *match_ty);
void grove_llvm_emit_numeric_match_stmt(Gen *g, GroveAst *s, GroveType *match_ty);
void grove_llvm_emit_enum_match_stmt(Gen *g, GroveAst *s, GroveType *match_ty, GroveAst *en);
GroveStr grove_llvm_backend_static_str(const char *s);
LLVMValueRef grove_llvm_emit_general_match_cond(Gen *g, GroveAst *pat, GroveAst *arm, GroveStr tmp_name);
void grove_llvm_emit_general_match_stmt(Gen *g, GroveAst *s, GroveType *match_ty);
void grove_llvm_emit_match_stmt(Gen *g, GroveAst *s);
LLVMValueRef grove_llvm_emit_when_expr(Gen *g, GroveAst *s);
void grove_llvm_emit_when_stmt(Gen *g, GroveAst *s);
void grove_llvm_emit_deferred_from(Gen *g, size_t floor);
void grove_llvm_emit_for_range(Gen *g, GroveAst *s);
void grove_llvm_emit_stmt(Gen *g, GroveAst *s);
void grove_llvm_bind_tuple_pattern_value(Gen *g, GroveAst *pattern, GroveType *tuple_ty, LLVMValueRef value, bool immutable);
void grove_llvm_emit_c_export_wrapper(Gen *g, FnSym *fs);
void grove_llvm_emit_function_sym(Gen *g, FnSym *fs);
void grove_llvm_emit_function(Gen *g, GroveAst *fn);
bool grove_llvm_emit_reachable_functions(Gen *g);
char *grove_llvm_global_const_name(Gen *g, GroveAst *v);
LLVMValueRef grove_llvm_const_init_value(Gen *g, GroveAst *e, GroveType *bt, const char *base_name);
void grove_llvm_emit_exported_const(Gen *g, GroveAst *v);
bool grove_llvm_setup_target(Gen *g, char **triple_out);
bool grove_llvm_optimize_module(Gen *g);
void grove_llvm_dump_backend_ir(GroveCompiler *c, const char *input_path, const char *ir);
bool grove_llvm_emit_file(Gen *g, GroveOutputKind out, const char *path);
bool grove_backend_emit(GroveCompiler *c, const GroveIrModule *module);
bool grove_llvm_link_output(Gen *g, const char *object_path, const char *output_path);

#endif
