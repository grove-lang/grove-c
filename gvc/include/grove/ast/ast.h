#ifndef GROVE_AST_AST_H
#define GROVE_AST_AST_H

#include <grove/sema/type.h>
#include <grove/source/span.h>
#include <grove/support/str.h>
#include <grove/support/vec.h>

typedef struct GroveCompiler GroveCompiler;

typedef enum GroveAstKind {
    AST_MODULE,
    AST_USE,
    AST_ATTR,
    AST_STRUCT,
    AST_DATA,
    AST_TYPE_SIGNATURE,
    AST_TRAIT,
    AST_TRAIT_METHOD,
    AST_TRAIT_IMPL,
    AST_ENUM,
    AST_FIELD,
    AST_VARIANT,
    AST_FUNCTION,
    AST_MACRO,
    AST_MACRO_RULE,
    AST_MACRO_CAPTURE,
    AST_MACRO_REPEAT,
    AST_MACRO_SPREAD,
    AST_MACRO_TOKEN,
    AST_PARAM,
    AST_BLOCK,
    AST_VAR,
    AST_RETURN,
    AST_BREAK,
    AST_CONTINUE,
    AST_DELETE,
    AST_DEFER,
    AST_IF,
    AST_COMPTIME_IF,
    AST_FOR,
    AST_MATCH,
    AST_MATCH_ARM,
    AST_WHEN,
    AST_EXPR_STMT,
    AST_ASSIGN,
    AST_NAME,
    AST_INT,
    AST_FLOAT,
    AST_BOOL,
    AST_STRING,
    AST_UNIT,
    AST_UNIT_FN,
    AST_TRY,
    AST_TERNARY,
    AST_BINARY,
    AST_UNARY,
    AST_CALL,
    AST_FIELD_ACCESS,
    AST_STATIC_ACCESS,
    AST_INDEX,
    AST_CAST,
    AST_ARRAY_LITERAL,
    AST_REPEATED_ARRAY,
    AST_TUPLE,
    AST_NUMERIC_FIELD_ACCESS,
    AST_STRUCT_LITERAL,
    AST_RANGE,
    AST_PATTERN_WILDCARD,
    AST_PATTERN_BIND,
    AST_TUPLE_PATTERN,
    AST_PATTERN_ENUM,
    AST_PATTERN_RANGE,
} GroveAstKind;

typedef struct GroveAst {
    GroveAstKind kind;
    GroveSpan span;
    GroveStr name;
    GroveStr extra;
    /* Optional namespace alias on AST_USE: `use std:task as tsk`. */
    GroveStr alias;
    GroveType *type;
    /* Trait type including explicit generic arguments on `impl Trait<...> for Type`. */
    GroveType *trait_type;
    GroveVec children;
    /* Attributes that decorate a lexical statement or block. Declaration
       attributes remain in children for the established declaration layout;
       this separate vector lets policies annotate every scope without making
       annotations executable statements. */
    GroveVec annotations;
    struct GroveAst *a;
    struct GroveAst *b;
    struct GroveAst *c;
    /* Dedicated declaration identity for AST_NAME. `c` is intentionally
       shared by calls/operators/field resolution, so it cannot be the sole
       carrier of a local binding across macro lowering and backend passes. */
    struct GroveAst *binding_decl;
    /* For a resolved generic call, this is the concrete declaration instance
       inferred by sema. Code generation consumes it instead of rebuilding
       type inference from transient backend storage. */
    GroveType *call_actual;
    /* `flag` keeps the established ABI-by-reference marker for parameters.
       `is_mut_ref` distinguishes &self / mutable borrows from read-only self. */
    bool flag;
    bool is_mut_ref;
    bool macro;
    /* Source metadata uses @name(...). Compiler directives use @[name(...)];
       keeping the class on the node means every later phase can reject a
       metadata spelling where a code-generation contract is required. */
    bool is_compiler_attr;
    bool is_pub;
    bool is_const;
    /* Immutable ordinary function parameter (`const value: T`), distinct from a const generic. */
    bool is_const_param;
    bool is_export;
    bool is_extern;
    /* Source-level `inline fun`: semantic function declaration emitted with
       LLVM's alwaysinline contract and passed through the optimization pipeline. */
    bool is_inline;
    bool is_variadic;
    bool is_local;
    bool is_capture;
    /* Compiler-created declarations are intentionally excluded from source
       quality diagnostics such as unused-parameter warnings. */
    bool is_generated;
    /* An associated type declaration inside a trait/implementation. */
    bool is_associated_type;
    /* Semantic provenance for a local whose current value originates in the
       active method receiver. It is compiler metadata only; it does not
       change source syntax or runtime layout. */
    bool is_receiver_derived;
    /* Generic parameters may be a heterogenous type pack (`T...`) or a
       compile-time integer parameter (`const N: USize`). */
    bool is_type_pack;
    bool is_const_generic;
    /* Parser recovery marker. Invalid declarations stay in the AST only so
       module parsing can continue; semantic registries must ignore them. */
    bool is_invalid;
    /* Semantic validation of annotations is idempotent because the same AST
       is visited by declaration and lexical-scope passes. */
    bool annotations_validated;
    bool local_registered;
    /* Recomputed after semantic resolution for W101/W102. This counter is
       diagnostic-only; it never affects lowering or code generation. */
    uint32_t use_count;
    /* Set only by the post-resolution warning pass to deduplicate W103 when
       a lowered local declaration is reachable through more than one AST edge. */
    bool warning_unreachable_emitted;
    uint64_t local_id;
    GroveType *value_type;
    struct GroveAst *receiver_decl;
    /* Trait metadata is resolved semantically.  Calls retain the declared
       trait requirement when their receiver is still a bounded generic; LLVM
       selects the concrete implementation only after monomorphization. */
    struct GroveAst *trait_decl;
    struct GroveAst *trait_method;
    /* Semantic protocol metadata for postfix `?`. These are resolved from
       annotated declarations; no Result/Option or variant spelling is stored
       in the compiler. */
    struct GroveAst *try_impl;
    struct GroveAst *try_from_residual_impl;
    struct GroveAst *try_control_flow;
    struct GroveAst *try_break_variant;
    struct GroveAst *try_continue_variant;
    GroveType *try_residual_type;
    /* Declarative macros carry their lexical declaration block (or type
       owner) independently from the normal semantic ownership links.  Macro
       expansions retain their definition origin so nested helper macros obey
       definition-site lookup rather than accidentally capturing call-site
       locals. */
    struct GroveAst *macro_scope;
    struct GroveAst *macro_origin;
    bool comptime_evaluating;
    /* `when` keeps its subject separately from expression-context state. */
    bool when_has_subject;
    /* An AST_MATCH_ARM with this flag stores a relative `when value { < rhs => ... }` test. */
    bool when_relative;
    /* Set only by the `format_args` macro intrinsic.  This marks a stack-bound
       render closure; semantic analysis rejects storage/return escape sites. */
    bool ephemeral_format_args;
    bool call_resolved;
    struct GroveAst *match_eq_target;
    GroveStr abi;
    uint64_t int_value;
    double float_value;
} GroveAst;

GroveAst *grove_ast(GroveCompiler *compiler, GroveAstKind kind, GroveSpan span);

#endif
