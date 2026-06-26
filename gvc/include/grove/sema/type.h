#ifndef GROVE_SEMA_TYPE_H
#define GROVE_SEMA_TYPE_H

#include <stdint.h>

#include <grove/source/span.h>
#include <grove/support/str.h>
#include <grove/support/vec.h>

typedef struct GroveAst GroveAst;
typedef struct GroveCompiler GroveCompiler;

typedef enum GroveTypeKind {
    TYPE_INVALID,
    TYPE_UNIT,
    TYPE_BOOL,
    TYPE_I8, TYPE_I16, TYPE_I32, TYPE_I64, TYPE_I128,
    TYPE_U8, TYPE_U16, TYPE_U32, TYPE_U64, TYPE_U128,
    TYPE_F8, TYPE_F16, TYPE_F32, TYPE_F64, TYPE_F128,
    TYPE_USIZE,
    TYPE_POINTER,
    TYPE_SLICE,
    /* Structural fixed aggregates. Tuple elements are held in args; a fixed
       array keeps its element type in elem and the resolved element count in length. */
    TYPE_TUPLE,
    TYPE_ARRAY,
    TYPE_NAMED,
    TYPE_GENERIC,
    TYPE_FUNCTION,
} GroveTypeKind;

typedef struct GroveType {
    GroveTypeKind kind;
    GroveStr name;
    struct GroveType *elem;
    /* TYPE_TUPLE element types and generic arguments. */
    GroveVec args;
    /* TYPE_ARRAY length. length_expr preserves the parsed compile-time
       expression until semantic analysis resolves it. */
    uint64_t length;
    GroveAst *length_expr;
    /* A pack is a final tuple-pattern element (`T...`). It is a structural
       pattern variable, not an erased runtime type. */
    bool is_pack;
    /* `[T; N]` may use an in-scope const generic N while matching a generic
       pattern. Concrete array values always keep `length` resolved. */
    bool length_is_const_param;
    GroveStr length_param;
    GroveAst *decl;
} GroveType;

GroveType *grove_type(GroveCompiler *compiler, GroveTypeKind kind, GroveSpan span);
bool grove_type_is_unit(const GroveType *type);
bool grove_type_same(const GroveType *left, const GroveType *right);

#endif
