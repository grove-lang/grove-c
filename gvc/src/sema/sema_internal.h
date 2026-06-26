#ifndef GROVE_SEMA_INTERNAL_H
#define GROVE_SEMA_INTERNAL_H

#include <grove/ast/ast.h>
#include <grove/diag/diag.h>
#include <grove/driver/session.h>
#include <grove/resolve/resolve.h>
#include <grove/sema/sema.h>
#include <grove/sema/type.h>
#include <grove/support/arena.h>
#include <grove/support/str.h>
#include <grove/support/vec.h>

#include <stdlib.h>
#include <string.h>
#include <stdint.h>

typedef struct Sym { GroveStr name; GroveAst *node; bool immutable; } Sym;
/* A warning policy travels with semantic scope just like value/type lookup.
 * This makes @[warn(...)] affect diagnostics emitted during resolution and
 * type checking, not only the compiler's later quality-warning sweep. */
typedef struct Scope {
    GroveCompiler *c;
    GroveVec syms;
    struct Scope *parent;
    GroveType *return_type;
    GroveStr function_name;
    GroveStr receiver_name;
    bool strict;
    GroveAst *module;
    uint32_t warning_suppression;
} Scope;
typedef enum CtEvalStatus { CT_EVAL_OK, CT_EVAL_DEFERRED, CT_EVAL_INVALID } CtEvalStatus;
typedef enum CtValueKind { CT_VALUE_BOOL, CT_VALUE_INT, CT_VALUE_FLOAT, CT_VALUE_STRING } CtValueKind;
typedef struct CtValue { CtValueKind kind; bool boolean; int64_t integer; double floating; GroveStr string; } CtValue;
typedef struct TypeBind { GroveStr name; GroveType *type; bool bound; } TypeBind;
typedef struct InferCtx { GroveCompiler *c; GroveAst *decl; TypeBind binds[32]; size_t len; bool failed; } InferCtx;
typedef struct CallInfo { GroveStr name; GroveStr recv; GroveType *recv_type; bool has_recv; bool instance; bool namespace_call; GroveStr namespace_path; } CallInfo;

Sym *grove_sema_lookup(Scope *s, GroveStr name);
/* Grove resolves the same spelling by syntactic context. `name()` reads the
   value namespace, `Type:member()` reads the type namespace, and
   `module:item()` reads module aliases. Keeping these lookups explicit avoids
   false collisions while preserving lexical shadowing inside each namespace. */
Sym *grove_sema_lookup_value(Scope *s, GroveStr name);
Sym *grove_sema_lookup_type(Scope *s, GroveStr name);
Sym *grove_sema_lookup_namespace(Scope *s, GroveStr name);
/* `:` accepts either a type or a module alias. This helper preserves lexical
   shadowing between those two competing static-path bases. */
Sym *grove_sema_lookup_static_base(Scope *s, GroveStr name);
int grove_sema_declaration_scope_distance(Scope *scope, GroveAst *decl);
GroveStr grove_sema_import_local_name(GroveStr path);
bool grove_sema_is_namespace_alias(GroveAst *n);
/* A dot access may only target a runtime value. This predicate recognizes an
   imported module alias in the static namespace while preserving a local value
   that intentionally shadows the same spelling. */
bool grove_sema_static_base_is_namespace_alias(Scope *scope, GroveAst *base);
/* Reject a source-level `module.member` access before any callee-specific
   analysis can reinterpret it. Compiler-generated hygienic paths carry an
   explicit module key in `extra` and do not take this source-syntax path. */
bool grove_sema_reject_dot_namespace_access(Scope *scope, GroveAst *access);
bool grove_sema_module_matches_use_path(GroveAst *m, GroveStr use_path);
GroveStr grove_sema_use_module_key(GroveAst *u);
bool grove_sema_importable_decl_kind(GroveAst *n);
void grove_sema_define_one_symbol_from_module(Scope *top, GroveAst *m, GroveStr wanted, GroveAst *use_site, bool *found);
void grove_sema_define_use_import(Scope *top, GroveAst *u);
void grove_sema_define(Scope *s, GroveAst *node, bool imm);
bool grove_sema_delete_current(Scope *s, GroveStr name);
GroveType *grove_sema_make_type(GroveCompiler *c, GroveTypeKind kind, GroveSpan span);
bool grove_sema_primitive_kind_from_name(GroveStr name, GroveTypeKind *out);
bool grove_sema_type_is_unit(GroveType *t);
bool grove_sema_type_is_numeric(GroveType *t);
bool grove_sema_type_is_integer(GroveType *t);
GroveStr grove_sema_type_display_name(GroveCompiler *c, GroveType *t);
GroveAst *grove_sema_find_type_signature_decl(Scope *scope, GroveStr name);
/* A one-alternative type declaration is a transparent type alias. Multi-
 * alternative type declarations remain type signatures for generic bounds. */
GroveAst *grove_sema_transparent_alias_decl(Scope *scope, GroveType *type);
GroveType *grove_sema_expand_transparent_alias(Scope *scope, GroveType *type);
bool grove_sema_type_matches_signature_decl(Scope *scope, GroveType *actual, GroveAst *sig);
bool grove_sema_type_satisfies_signature(Scope *scope, GroveType *actual, GroveType *signature_ty);
bool grove_sema_generic_constraint_ok(Scope *scope, GroveAst *generic_param, GroveType *actual);
GroveAst *grove_sema_find_trait_decl_visible(Scope *scope, GroveStr name);
GroveAst *grove_sema_find_trait_method(GroveAst *trait, GroveStr name);
GroveAst *grove_sema_trait_impl_generic_param(GroveAst *impl);
GroveType *grove_sema_trait_impl_receiver_type(Scope *scope, GroveAst *impl);
bool grove_sema_trait_impl_applies(Scope *scope, GroveAst *impl, GroveType *actual);
bool grove_sema_type_implements_trait(Scope *scope, GroveType *actual, GroveStr trait_name);
GroveAst *grove_sema_select_trait_method(Scope *scope, GroveType *receiver, GroveStr method_name, GroveAst **trait_out, GroveAst **impl_out);
void grove_sema_prepare_trait_impl_targets(Scope *scope);
void grove_sema_validate_traits(Scope *scope);
GroveAst *grove_sema_generic_param_for_type(Scope *scope, GroveType *t);
bool grove_sema_type_is_numeric_semantic(Scope *scope, GroveType *t);
CtEvalStatus grove_sema_sema_eval_comptime_sizeof_type(Scope *scope, GroveType *t, int64_t *out);
CtEvalStatus grove_sema_sema_eval_comptime_cast(Scope *scope, GroveAst *e, CtValue in, CtValue *out);
CtEvalStatus grove_sema_sema_eval_comptime_binary_numeric(GroveAst *e, CtValue a, CtValue b, CtValue *out);
CtEvalStatus grove_sema_sema_eval_comptime_value(Scope *scope, GroveAst *e, CtValue *out);
CtEvalStatus grove_sema_sema_eval_comptime_bool(Scope *scope, GroveAst *e, bool *out);
void grove_sema_sema_comptime_if(Scope *scope, GroveAst *e, bool expression_context);
bool grove_sema_same_module_file(GroveAst *a, GroveAst *b);
/* Private struct storage is readable/writable from the receiver's own
   lexical access chain.  The check receives the actual base expression so
   `self.blocks.ptr` remains internal while `other.blocks.ptr` does not. */
/* True when an expression is rooted in the active method receiver, including
   locals whose current value was derived from that receiver. */
bool grove_sema_access_is_method_self(Scope *scope, GroveAst *access_base);
bool grove_sema_private_field_access_allowed(Scope *scope, GroveAst *struct_decl,
                                             GroveAst *field, GroveAst *access_base);
void grove_sema_check_field_visibility(Scope *scope, GroveType *base, GroveStr field_name,
                                       GroveSpan span, bool literal_init, GroveAst *access_base);
bool grove_sema_type_same(GroveType *a, GroveType *b);
bool grove_sema_type_is_named(GroveType *t, const char *name);
GroveType *grove_sema_make_slice_u8_type(GroveCompiler *c, GroveSpan span);
bool grove_sema_type_is_slice_equality_pair(GroveType *a, GroveType *b);
bool grove_sema_type_is_pointer_u8(GroveType *t);
bool grove_sema_validate_aggregate_type(Scope *scope, GroveType *type);
bool grove_sema_bind_tuple_pattern(Scope *scope, GroveAst *pattern, GroveType *tuple, bool immutable);
GroveType *grove_sema_tuple_field_type(Scope *scope, GroveAst *access, GroveType *base);
bool grove_sema_check_array_index(Scope *scope, GroveAst *index, GroveType *base);
GroveType *grove_sema_infer_array_literal_type(Scope *scope, GroveAst *expr, GroveType *expected);
bool grove_sema_types_compatible(GroveType *from, GroveAst *from_expr, GroveType *to);
GroveAst *grove_sema_decl_module(GroveCompiler *c, GroveAst *decl);
bool grove_sema_decl_visible_from(Scope *scope, GroveAst *decl);
GroveAst *grove_sema_resolve_namespace_const(Scope *scope, GroveAst *access);
bool grove_sema_compiler_has_toplevel(Scope *scope, GroveStr name, GroveAstKind a, GroveAstKind b);
GroveAst *grove_sema_find_struct_decl_visible(Scope *scope, GroveStr name);
GroveAst *grove_sema_find_enum_decl_visible(Scope *scope, GroveStr name);
GroveAst *grove_sema_find_struct_decl(GroveCompiler *c, GroveStr name);
GroveAst *grove_sema_find_enum_decl(GroveCompiler *c, GroveStr name);
GroveAst *grove_sema_find_enum_variant_in(GroveAst *en, GroveStr variant);
GroveAst *grove_sema_find_enum_variant(GroveCompiler *c, GroveStr enum_name, GroveStr variant);
GroveType *grove_sema_substitute_type(GroveCompiler *c, GroveType *t, GroveAst *generic_decl, GroveType *actual);
GroveType *grove_sema_static_base_type(GroveCompiler *c, GroveAst *base);
int grove_sema_struct_field_index(GroveCompiler *c, GroveType *base, GroveStr field, GroveType **out_type);
GroveAst *grove_sema_find_struct_field_node(GroveCompiler *c, GroveType *base, GroveStr field, GroveAst **out_struct);
bool grove_sema_type_exists(Scope *scope, GroveType *t);
GroveAst *grove_sema_resolve_qualified_type(Scope *scope, GroveType *t);
bool grove_sema_is_generic_param_node(GroveAst *p);
bool grove_sema_is_const_generic_param_node(GroveAst *p);
bool grove_sema_is_scope_generic_param_node(GroveAst *p);
bool grove_sema_is_value_param_node(GroveAst *p);
size_t grove_sema_generic_param_count(GroveAst *decl);
GroveAst *grove_sema_generic_param_at(GroveAst *decl, size_t index);
bool grove_sema_is_generic_param_name(GroveAst *decl, GroveStr name, size_t *out_index);
void grove_sema_infer_ctx_init(InferCtx *ic, GroveCompiler *c, GroveAst *decl);
bool grove_sema_type_contains_unbound_generic(InferCtx *ic, GroveType *t);
bool grove_sema_bind_generic_type(InferCtx *ic, size_t idx, GroveType *actual);
bool grove_sema_unify_generic_type(InferCtx *ic, GroveType *pattern, GroveType *actual);
GroveType *grove_sema_clone_type_with_bindings(GroveCompiler *c, GroveType *t, InferCtx *ic);
GroveType *grove_sema_actual_type_from_bindings(GroveCompiler *c, GroveAst *decl, InferCtx *ic);
bool grove_sema_seed_bindings_from_explicit_type(InferCtx *ic, GroveType *explicit_ty);
int grove_sema_generic_arg_score(InferCtx *ic, GroveType *arg, GroveAst *arg_expr, GroveType *param);
GroveType *grove_sema_explicit_call_generic_args_on_call(GroveAst *call);
GroveType *grove_sema_explicit_receiver_generic_args_on_call(GroveAst *call);
bool grove_sema_seed_unbound_bindings_from_explicit_type(InferCtx *ic, GroveType *explicit_ty);
size_t grove_sema_function_value_param_count(GroveAst *fn);
GroveAst *grove_sema_function_value_param_at(GroveAst *fn, size_t index);
void grove_sema_ensure_implicit_method_param_types(Scope *scope, GroveAst *fn);
bool grove_sema_function_is_macro(GroveAst *fn);
/* A flattened member function remains in the module's declaration registry
   for lowering/codegen, but belongs to its aggregate's member namespace. */
bool grove_sema_function_is_inherent_member(const GroveAst *fn);
GroveStr grove_sema_recv_name_from_static_base(GroveAst *base);
GroveStr grove_sema_call_public_name(GroveAst *call);
int grove_sema_arg_score(GroveType *arg, GroveAst *arg_expr, GroveType *param);
CallInfo grove_sema_analyze_call(Scope *scope, GroveAst *call);
bool grove_sema_receiver_matches(Scope *scope, GroveStr declared_recv, GroveType *actual_recv_type);
GroveType *grove_sema_infer_call_type(Scope *scope, GroveAst *call, GroveType *expected, GroveAst **target_out);
bool grove_sema_is_operator_method_name(GroveStr name);
GroveAst *grove_sema_make_operator_method_call(Scope *scope, GroveAst *bin);
GroveType *grove_sema_infer_operator_method_type(Scope *scope, GroveAst *bin, GroveAst **target_out);
void grove_sema_diag_operator_not_defined(Scope *scope, GroveAst *bin, GroveType *a, GroveType *b);
GroveType *grove_sema_first_return_type(Scope *scope, GroveAst *n, GroveType *expected);
GroveType *grove_sema_block_trailing_type(Scope *scope, GroveAst *block, GroveType *expected);
GroveType *grove_sema_unit_function_type_from_expected_or_body(Scope *scope, GroveAst *e, GroveType *expected);
GroveType *grove_sema_infer_expr_type_expected(Scope *scope, GroveAst *e, GroveType *expected);
GroveType *grove_sema_infer_expr_type(Scope *scope, GroveAst *e);
bool grove_sema_callable_name_exists(Scope *scope, GroveAst *call);
bool grove_sema_expr_is_lvalue(GroveAst *e);
Sym *grove_sema_root_binding_for_lvalue(Scope *scope, GroveAst *e);
bool grove_sema_lvalue_roots_in_immutable_binding(Scope *scope, GroveAst *e, GroveStr *out_name);
void grove_sema_sema_callee_parts(Scope *scope, GroveAst *callee);
void grove_sema_sema_call(Scope *scope, GroveAst *e);
bool grove_sema_sema_enum_constructor_expected(Scope *scope, GroveAst *call, GroveType *expected);
void grove_sema_check_match_exhaustive(Scope *scope, GroveAst *m);
void grove_sema_sema_expr(Scope *scope, GroveAst *e);
bool grove_sema_stmt_guarantees_return(GroveAst *s);
void grove_sema_register_local_decl(Scope *scope, GroveAst *node);
bool grove_sema_node_in_function_body(GroveAst *fn, GroveAst *want, GroveAst *n);
bool grove_sema_local_function_owns_binding(GroveAst *fn, GroveAst *decl);
bool grove_sema_module_directly_owns_decl(Scope *scope, GroveAst *decl);
GroveType *grove_sema_local_function_value_type(Scope *scope, GroveAst *fn);
bool grove_sema_capture_already_recorded(GroveAst *fn, GroveAst *decl);
void grove_sema_record_local_capture(Scope *scope, GroveAst *fn, GroveAst *decl, GroveSpan span);
void grove_sema_collect_local_captures_walk(Scope *scope, GroveAst *fn, GroveAst *n);
void grove_sema_resolve_local_method_receiver(Scope *scope, GroveAst *fn);
void grove_sema_sema_local_function(Scope *scope, GroveAst *fn);
void grove_sema_sema_local_aggregate(Scope *scope, GroveAst *node);
bool grove_sema_is_local_item(GroveAst *node);
void grove_sema_sema_stmt(Scope *scope, GroveAst *s);
GroveAst *grove_sema_find_attr(GroveAst *decl, const char *name);
GroveAst *grove_sema_find_compiler_attr(GroveAst *decl, const char *name);
GroveAst *grove_sema_find_compiler_attr_value(GroveAst *decl, const char *name, const char *value);
GroveAst *grove_sema_find_attr_named_arg(GroveAst *attr, const char *name);
bool grove_sema_attr_is_intrinsic(GroveAst *fn, GroveStr *out_name);
const char *grove_sema_decl_kind_for_annotation(GroveAst *n);
/* Annotation helpers accept declaration attributes and lexical statement/block
 * attributes. They are shared by sema, the warning pass and LSP analysis. */
void grove_sema_validate_decl_annotations(GroveCompiler *c, GroveAst *n);
uint32_t grove_sema_warning_mask_for_node(const GroveAst *node);
bool grove_sema_warning_is_suppressed(const Scope *scope, uint32_t category);
void grove_sema_emit_decl_use_annotations(Scope *scope, GroveAst *decl, GroveSpan use_span);
bool grove_sema_valid_intrinsic(GroveStr s);
void grove_sema_seed_core_prelude(Scope *top);
bool grove_sema_module(GroveCompiler *c, GroveAst *root);
bool grove_sema_verify_resolved_calls_walk(GroveCompiler *c, GroveAst *n, GroveVec *seen);
bool grove_resolve_all_call_targets(GroveCompiler *c);

#endif
