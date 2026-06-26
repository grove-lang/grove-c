#include "../sema/sema_internal.h"

typedef enum GroveSymbolNamespace {
    GROVE_SYM_VALUE,
    GROVE_SYM_TYPE,
    GROVE_SYM_MODULE,
    GROVE_SYM_MACRO,
} GroveSymbolNamespace;

static GroveSymbolNamespace grove_sema_symbol_namespace(const GroveAst *node) {
    if (!node) return GROVE_SYM_VALUE;
    if (grove_sema_is_namespace_alias((GroveAst *)node)) return GROVE_SYM_MODULE;
    if (node->kind == AST_STRUCT || node->kind == AST_DATA || node->kind == AST_ENUM ||
        node->kind == AST_TYPE_SIGNATURE || node->kind == AST_TRAIT ||
        grove_sema_is_scope_generic_param_node((GroveAst *)node))
        return GROVE_SYM_TYPE;
    if (node->kind == AST_MACRO) return GROVE_SYM_MACRO;
    return GROVE_SYM_VALUE;
}

static Sym *grove_sema_lookup_in_namespace(Scope *s, GroveStr name, GroveSymbolNamespace wanted) {
    for (Scope *it = s; it; it = it->parent) {
        for (size_t i = 0; i < it->syms.len; ++i) {
            Sym *sym = it->syms.items[i];
            if (grove_str_eq(sym->name, name) &&
                grove_sema_symbol_namespace(sym->node) == wanted)
                return sym;
        }
    }
    return NULL;
}

Sym *grove_sema_lookup_value(Scope *s, GroveStr name) {
    return grove_sema_lookup_in_namespace(s, name, GROVE_SYM_VALUE);
}

Sym *grove_sema_lookup_type(Scope *s, GroveStr name) {
    return grove_sema_lookup_in_namespace(s, name, GROVE_SYM_TYPE);
}

Sym *grove_sema_lookup_namespace(Scope *s, GroveStr name) {
    return grove_sema_lookup_in_namespace(s, name, GROVE_SYM_MODULE);
}

Sym *grove_sema_lookup_static_base(Scope *s, GroveStr name) {
    for (Scope *it = s; it; it = it->parent) {
        for (size_t i = 0; i < it->syms.len; ++i) {
            Sym *sym = it->syms.items[i];
            if (!grove_str_eq(sym->name, name)) continue;
            GroveSymbolNamespace ns = grove_sema_symbol_namespace(sym->node);
            if (ns == GROVE_SYM_TYPE || ns == GROVE_SYM_MODULE) return sym;
        }
    }
    return NULL;
}

/* Runtime-name helper for internal callers. Callers
   should use the context-specific helpers above. */
Sym *grove_sema_lookup(Scope *s, GroveStr name) {
    return grove_sema_lookup_value(s, name);
}

int grove_sema_declaration_scope_distance(Scope *scope, GroveAst *decl) {
    int distance = 0;
    for (Scope *it = scope; it; it = it->parent, ++distance) {
        for (size_t i = 0; i < it->syms.len; ++i) {
            Sym *sym = it->syms.items[i];
            if (sym && sym->node == decl) return distance;
        }
    }
    return -1;
}

void grove_sema_define(Scope *s, GroveAst *node, bool imm) {
    /* Inherent methods are stored in the flattened module registry for
       lowering and LLVM, never in the module value namespace.  Keep this
       guard at the scope boundary as a backstop: future passes may register
       every AST_FUNCTION mechanically without turning `Type:method` into a
       false collision with a free value or imported module alias. */
    if (!s || !node) return;
    if (!s->parent && grove_sema_function_is_inherent_member(node)) return;
    GroveSymbolNamespace node_ns = grove_sema_symbol_namespace(node);
    for (size_t i = 0; i < s->syms.len; ++i) {
        Sym *old = s->syms.items[i];
        if (!grove_str_eq(old->name, node->name)) continue;
        if (old->node == node) { old->immutable = old->immutable && imm; return; }
        GroveSymbolNamespace old_ns = grove_sema_symbol_namespace(old->node);
        /* `result()` and `result:Ok()` are different syntactic contexts, as
           are `Type:make()` and a value called `Type`. A type and a module
           alias both occupy the left side of `:`, so those remain a real
           ambiguity and are rejected below. */
        if (node_ns != old_ns) {
            if ((node_ns == GROVE_SYM_MODULE && old_ns == GROVE_SYM_TYPE) ||
                (node_ns == GROVE_SYM_TYPE && old_ns == GROVE_SYM_MODULE)) {
                grove_diag(s->c, GROVE_DIAG_ERROR, s->parent ? "E202" : "E201", node->span,
                          "rename the module alias or type because both are used before ':'",
                          "module alias/type collision for '%.*s'", (int)node->name.len, node->name.data);
                return;
            }
            continue;
        }
        if (node_ns == GROVE_SYM_VALUE && node->kind == AST_FUNCTION &&
            old->node && old->node->kind == AST_FUNCTION) break;
        if (node_ns == GROVE_SYM_MODULE) { old->node = node; old->immutable = imm; return; }
        grove_diag(s->c, GROVE_DIAG_ERROR, s->parent ? "E202" : "E201", node->span,
                  s->parent ? "rename this binding" : "choose a unique top-level name",
                  s->parent ? "duplicate binding '%.*s' in the same scope" : "duplicate symbol '%.*s'",
                  (int)node->name.len, node->name.data);
        return;
    }
    Sym *sym = grove_arena_alloc(&s->c->arena, sizeof(Sym), _Alignof(Sym));
    sym->name = node->name;
    sym->node = node;
    sym->immutable = imm;
    grove_vec_push(&s->syms, sym);
}


bool grove_sema_delete_current(Scope *s, GroveStr name) {
    if (!s || !name.data) return false;
    bool removed = false;
    /* Delete is intentionally scope-local: remove every namespace entry with
       this spelling from the current scope only. Parent scopes are never
       searched or mutated, so a deleted shadow reveals the outer binding. */
    for (size_t i = 0; i < s->syms.len;) {
        Sym *sym = s->syms.items[i];
        if (sym && grove_str_eq(sym->name, name)) {
            memmove(&s->syms.items[i], &s->syms.items[i + 1],
                    (s->syms.len - i - 1) * sizeof(*s->syms.items));
            s->syms.len--;
            removed = true;
            continue;
        }
        i++;
    }
    return removed;
}
