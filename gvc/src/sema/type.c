#include "sema_internal.h"

GroveType *grove_type(GroveCompiler *compiler, GroveTypeKind kind, GroveSpan span) {
    (void)span;
    GroveType *type = grove_arena_alloc(&compiler->arena, sizeof(*type), _Alignof(GroveType));
    *type = (GroveType){ .kind = kind };
    return type;
}

bool grove_type_is_unit(const GroveType *type) {
    return !type || type->kind == TYPE_UNIT;
}

bool grove_type_same(const GroveType *left, const GroveType *right) {
    if (!left || !right) return false;

    if (left->kind != right->kind) {
        bool named_like = (left->kind == TYPE_NAMED || left->kind == TYPE_GENERIC) &&
                          (right->kind == TYPE_NAMED || right->kind == TYPE_GENERIC);
        if (!named_like) return false;
    }

    switch (left->kind) {
        case TYPE_FUNCTION:
            if (left->args.len != right->args.len) return false;
            for (size_t index = 0; index < left->args.len; ++index) {
                if (!grove_type_same(left->args.items[index], right->args.items[index])) return false;
            }
            return grove_type_same(left->elem, right->elem);

        case TYPE_POINTER:
        case TYPE_SLICE:
            return grove_type_same(left->elem, right->elem);

        case TYPE_ARRAY:
            return left->length == right->length && grove_type_same(left->elem, right->elem);

        case TYPE_TUPLE:
            if (left->args.len != right->args.len) return false;
            for (size_t index = 0; index < left->args.len; ++index)
                if (!grove_type_same(left->args.items[index], right->args.items[index])) return false;
            return true;

        case TYPE_NAMED:
        case TYPE_GENERIC:
            if (left->decl && right->decl && left->decl != right->decl) return false;
            if (!grove_str_eq(left->name, right->name)) return false;
            if (left->args.len != right->args.len) {
                if (!left->args.len || !right->args.len) return true;
                return false;
            }
            for (size_t index = 0; index < left->args.len; ++index) {
                if (!grove_type_same(left->args.items[index], right->args.items[index])) return false;
            }
            return true;

        default:
            return true;
    }
}
