#include "sema_internal.h"

#include <stdio.h>

/* Traits are declarations plus a registry of ordinary implementation
   functions.  No trait name or standard-library type appears in this file:
   lookup is entirely AST/type driven. */

static bool trait_named_type(GroveType *t, GroveStr name) {
    return t && (t->kind == TYPE_NAMED || t->kind == TYPE_GENERIC) && grove_str_eq(t->name, name);
}

GroveAst *grove_sema_find_trait_decl_visible(Scope *scope, GroveStr name) {
    if (!scope) return NULL;
    for (size_t mi = 0; mi < scope->c->modules.len; ++mi) {
        GroveAst *module = scope->c->modules.items[mi];
        for (size_t i = 0; module && i < module->children.len; ++i) {
            GroveAst *node = module->children.items[i];
            if (node && node->kind == AST_TRAIT && grove_str_eq(node->name, name) &&
                grove_sema_decl_visible_from(scope, node)) return node;
        }
    }
    return NULL;
}

GroveAst *grove_sema_find_trait_method(GroveAst *trait, GroveStr name) {
    for (size_t i = 0; trait && i < trait->children.len; ++i) {
        GroveAst *method = trait->children.items[i];
        if (method && method->kind == AST_TRAIT_METHOD && grove_str_eq(method->name, name)) return method;
    }
    return NULL;
}

GroveAst *grove_sema_trait_impl_generic_param(GroveAst *impl) {
    if (impl && impl->b && (grove_sema_is_generic_param_node(impl->b) || impl->b->is_type_pack)) return impl->b;
    /* Older parsed ASTs do not carry the dedicated target edge. Keep this
       structural fallback only for in-memory trees produced before the field
       existed; source parsing always sets impl->b now. */
    for (size_t i = 0; impl && i < impl->children.len; ++i) {
        GroveAst *node = impl->children.items[i];
        if ((grove_sema_is_generic_param_node(node) || (node && node->is_type_pack)) && impl->type && grove_str_eq(node->name, impl->type->name)) return node;
    }
    return NULL;
}

static bool generic_param_has_direct_bound(Scope *scope, GroveAst *param, GroveStr trait_name) {
    if (!param) return false;
    GroveType *bounds[64] = {0};
    size_t count = 0;
    if (param->type) bounds[count++] = param->type;
    for (size_t i = 0; i < param->children.len && count < 64; ++i) {
        GroveAst *bound = param->children.items[i];
        if (bound && bound->type) bounds[count++] = bound->type;
    }
    for (size_t i = 0; i < count; ++i) {
        if (trait_named_type(bounds[i], trait_name) && grove_sema_find_trait_decl_visible(scope, trait_name)) return true;
    }
    return false;
}

bool grove_sema_type_implements_trait(Scope *scope, GroveType *actual, GroveStr trait_name) {
    if (!scope || !actual) return false;
    GroveAst *generic = grove_sema_generic_param_for_type(scope, actual);
    if (generic && generic_param_has_direct_bound(scope, generic, trait_name)) return true;

    for (size_t mi = 0; mi < scope->c->modules.len; ++mi) {
        GroveAst *module = scope->c->modules.items[mi];
        for (size_t i = 0; module && i < module->children.len; ++i) {
            GroveAst *impl = module->children.items[i];
            if (!impl || impl->kind != AST_TRAIT_IMPL || impl->is_invalid || !grove_str_eq(impl->name, trait_name)) continue;
            if (!grove_sema_decl_visible_from(scope, impl)) continue;
            if (grove_sema_trait_impl_applies(scope, impl, actual)) return true;
        }
    }
    return false;
}

/* An implementation target is written in the implementation module, not at
   a call site.  Resolve its type-signature aliases and generic bounds from
   that lexical module.  This is essential for reusable trait impls such as
   `impl Display for Bytes`: callers need not independently import the
   alias that the implementation used to name its target. */
static Scope trait_impl_definition_scope(Scope *caller, GroveAst *impl) {
    Scope definition = *caller;
    GroveAst *module = grove_sema_decl_module(caller->c, impl);
    if (module) definition.module = module;
    definition.parent = NULL;
    definition.syms = (GroveVec){0};
    return definition;
}

static GroveType *trait_clone_type(GroveCompiler *c, GroveType *source) {
    if (!source) return NULL;
    GroveType *out = grove_type(c, source->kind, (GroveSpan){0});
    out->name = source->name;
    out->decl = source->decl;
    out->length = source->length;
    out->length_expr = source->length_expr;
    out->is_pack = source->is_pack;
    out->length_is_const_param = source->length_is_const_param;
    out->length_param = source->length_param;
    out->elem = trait_clone_type(c, source->elem);
    for (size_t i = 0; i < source->args.len; ++i)
        grove_vec_push(&out->args, trait_clone_type(c, source->args.items[i]));
    return out;
}

static GroveType *trait_clone_alias_pattern(GroveCompiler *c, GroveType *source,
                                             GroveAst *signature, GroveType *written_target) {
    if (!source) return NULL;
    if ((source->kind == TYPE_NAMED || source->kind == TYPE_GENERIC) && signature) {
        for (size_t i = 0; i < grove_sema_generic_param_count(signature); ++i) {
            GroveAst *generic = grove_sema_generic_param_at(signature, i);
            if (generic && grove_str_eq(generic->name, source->name) && i < written_target->args.len)
                return trait_clone_type(c, written_target->args.items[i]);
        }
    }
    GroveType *out = grove_type(c, source->kind, (GroveSpan){0});
    out->name = source->name;
    out->decl = source->decl;
    out->length = source->length;
    out->length_expr = source->length_expr;
    out->is_pack = source->is_pack;
    out->length_is_const_param = source->length_is_const_param;
    out->length_param = source->length_param;
    out->elem = trait_clone_alias_pattern(c, source->elem, signature, written_target);
    for (size_t i = 0; i < source->args.len; ++i)
        grove_vec_push(&out->args, trait_clone_alias_pattern(c, source->args.items[i], signature, written_target));
    return out;
}

/* A direct `impl Trait for Alias` has a concrete receiver only when Alias
   denotes one structural alternative.  Type families/unions intentionally do
   not collapse here: their implementation must use `impl Trait for T:
   Family`, where the receiver is explicitly generic.  This is normal type
   alias normalization, not a list of library aliases. */
GroveType *grove_sema_trait_impl_receiver_type(Scope *scope, GroveAst *impl) {
    if (!scope || !impl || impl->kind != AST_TRAIT_IMPL || !impl->type) return NULL;

    GroveAst *generic = grove_sema_trait_impl_generic_param(impl);
    /* Structural implementation targets such as `(T...)` and `[T; N]` are
       patterns, not aliases for a single named receiver. Preserve their full
       aggregate shape so trait lookup can perform structural matching. */
    if (generic && (impl->type->kind == TYPE_TUPLE || impl->type->kind == TYPE_ARRAY))
        return trait_clone_type(scope->c, impl->type);
    if (generic) {
        GroveType *receiver = grove_type(scope->c, TYPE_NAMED, impl->span);
        receiver->name = generic->name;
        return receiver;
    }

    Scope definition = trait_impl_definition_scope(scope, impl);
    GroveType *written = impl->type;
    if (written->kind == TYPE_NAMED || written->kind == TYPE_GENERIC) {
        GroveAst *signature = grove_sema_find_type_signature_decl(&definition, written->name);
        if (signature) {
            GroveType *only = NULL;
            size_t alternatives = 0;
            for (size_t i = 0; i < signature->children.len; ++i) {
                GroveAst *alt = signature->children.items[i];
                if (!alt || alt->kind != AST_PARAM || alt->is_const || !alt->type) continue;
                only = alt->type;
                alternatives++;
            }
            if (alternatives == 1) return trait_clone_alias_pattern(scope->c, only, signature, written);
        }
    }
    return trait_clone_type(scope->c, written);
}

static size_t trait_signature_alternative_count(GroveAst *signature, GroveType **only_out) {
    size_t count = 0;
    GroveType *only = NULL;
    for (size_t i = 0; signature && i < signature->children.len; ++i) {
        GroveAst *alt = signature->children.items[i];
        if (!alt || alt->kind != AST_PARAM || alt->is_const || !alt->type) continue;
        only = alt->type;
        count++;
    }
    if (only_out) *only_out = only;
    return count;
}

static GroveAst *trait_clone_impl_generic_param(GroveCompiler *c, GroveAst *source) {
    GroveAst *copy = grove_ast(c, AST_PARAM, source->span);
    copy->name = source->name;
    copy->is_const = true;
    copy->type = trait_clone_type(c, source->type);
    for (size_t i = 0; i < source->children.len; ++i) {
        GroveAst *bound = source->children.items[i];
        if (!bound || !bound->type) continue;
        GroveAst *bound_copy = grove_ast(c, AST_PARAM, bound->span);
        bound_copy->type = trait_clone_type(c, bound->type);
        grove_vec_push(&copy->children, bound_copy);
    }
    return copy;
}

static void trait_insert_impl_target_generic(GroveCompiler *c, GroveAst *impl, GroveAst *generic) {
    impl->b = generic;
    grove_vec_push(&impl->children, generic);
    if (impl->children.len > 1) {
        memmove(&impl->children.items[1], &impl->children.items[0],
                (impl->children.len - 1) * sizeof(impl->children.items[0]));
        impl->children.items[0] = generic;
    }
    for (size_t i = 0; i < impl->children.len; ++i) {
        GroveAst *method = impl->children.items[i];
        if (!method || method->kind != AST_FUNCTION) continue;
        grove_vec_push(&method->children, trait_clone_impl_generic_param(c, generic));
    }
}

/* A `type` declaration is a normal type pattern. A direct trait target that
   denotes one fully-instantiated structural alternative is concrete; a union
   or an uninstantiated generic type signature is a family and therefore gets
   the same internal representation as `for T: Family`. The syntax remains
   `impl Trait for Type`, and no library type name participates here. */
void grove_sema_prepare_trait_impl_targets(Scope *scope) {
    if (!scope || !scope->c) return;
    static uint64_t target_serial = 0;
    for (size_t mi = 0; mi < scope->c->modules.len; ++mi) {
        GroveAst *module = scope->c->modules.items[mi];
        Scope definition = { scope->c, {0}, NULL, NULL, {0}, {0}, scope->strict, module, 0 };
        /* Trait-target normalization runs before the regular per-module
           semantic pass. Give this definition scope the same imports and
           local type declarations that the ordinary pass will see; otherwise
           `impl Display for T: UnsignedInteger` cannot recognize a public
           type family imported from core:types and is misclassified as an
           invalid concrete implementation. */
        if (!module->flag) grove_sema_seed_core_prelude(&definition);
        for (size_t di = 0; module && di < module->children.len; ++di) {
            GroveAst *decl = module->children.items[di];
            if (!decl || decl->is_local) continue;
            if (decl->kind == AST_USE) grove_sema_define_use_import(&definition, decl);
            if (decl->kind == AST_STRUCT || decl->kind == AST_DATA || decl->kind == AST_ENUM ||
                decl->kind == AST_TYPE_SIGNATURE || decl->kind == AST_TRAIT)
                grove_sema_define(&definition, decl, true);
        }
        for (size_t i = 0; module && i < module->children.len; ++i) {
            GroveAst *impl = module->children.items[i];
            if (!impl || impl->kind != AST_TRAIT_IMPL || impl->is_invalid ||
                !impl->type ||
                !(impl->type->kind == TYPE_NAMED || impl->type->kind == TYPE_GENERIC)) continue;

            /* The namespace separator and generic-bound separator are both
               `:`.  Parse type paths eagerly so normal declarations can use
               `mod:Type`, then disambiguate trait targets with the actual
               import scope: an imported namespace on the left means a
               qualified concrete target; otherwise `T: Bound` is a generic
               implementation target. This keeps the language grammar small
               without hard-coding any module or trait names. */
            if (!grove_sema_trait_impl_generic_param(impl) && impl->type->name.data) {
                const char *colon = memchr(impl->type->name.data, ':', impl->type->name.len);
                if (colon) {
                    GroveStr target_name = { impl->type->name.data, (size_t)(colon - impl->type->name.data) };
                    GroveStr bound_name = { colon + 1, impl->type->name.len - target_name.len - 1 };
                    if (!grove_sema_lookup_namespace(&definition, target_name)) {
                        GroveType *target = impl->type;
                        GroveType *bound = grove_type(scope->c, target->args.len ? TYPE_GENERIC : TYPE_NAMED, impl->span);
                        bound->name = bound_name;
                        bound->args = target->args;
                        target->args = (GroveVec){0};
                        target->kind = TYPE_NAMED;
                        target->name = target_name;
                        target->decl = NULL;

                        GroveAst *generic = grove_ast(scope->c, AST_PARAM, impl->span);
                        generic->name = target_name;
                        generic->is_const = true;
                        generic->type = bound;
                        trait_insert_impl_target_generic(scope->c, impl, generic);
                    }
                }
            }

            if (grove_sema_trait_impl_generic_param(impl)) continue;
            GroveAst *signature = grove_sema_find_type_signature_decl(&definition, impl->type->name);
            if (!signature) continue;
            GroveType *only = NULL;
            size_t alternatives = trait_signature_alternative_count(signature, &only);
            size_t parameters = grove_sema_generic_param_count(signature);
            bool concrete = alternatives == 1 && parameters == impl->type->args.len;
            if (concrete) continue;

            char generated[96];
            int length = snprintf(generated, sizeof(generated), "\x1ftrait_target_%llu",
                                  (unsigned long long)++target_serial);
            GroveAst *generic = grove_ast(scope->c, AST_PARAM, impl->span);
            generic->name = (GroveStr){ grove_arena_strndup(&scope->c->arena, generated, (size_t)length), (size_t)length };
            generic->is_const = true;
            generic->type = trait_clone_type(scope->c, impl->type);
            trait_insert_impl_target_generic(scope->c, impl, generic);
        }
        grove_vec_free(&definition.syms);
    }
}

/* Match a structural trait target. Packs are intentionally only valid as the
   final member of a tuple pattern. The pack's bound is checked once per
   concrete field, which is what lets `impl Debug for (T...): Debug` remain
   fully normal trait dispatch instead of a Debug-only compiler case. */
static bool trait_structural_pattern_matches(Scope *scope, GroveAst *impl,
                                             GroveType *pattern, GroveType *actual) {
    if (!pattern || !actual) return false;
    GroveAst *generic = grove_sema_trait_impl_generic_param(impl);
    if (pattern->kind == TYPE_TUPLE) {
        if (actual->kind != TYPE_TUPLE) return false;
        size_t pack_index = SIZE_MAX;
        for (size_t i = 0; i < pattern->args.len; ++i) {
            GroveType *field = pattern->args.items[i];
            if (field && field->is_pack) {
                if (i + 1 != pattern->args.len || pack_index != SIZE_MAX) return false;
                pack_index = i;
            }
        }
        size_t fixed = pack_index == SIZE_MAX ? pattern->args.len : pack_index;
        if ((pack_index == SIZE_MAX && actual->args.len != fixed) ||
            (pack_index != SIZE_MAX && actual->args.len < fixed)) return false;
        for (size_t i = 0; i < fixed; ++i) {
            if (!grove_sema_type_same(pattern->args.items[i], actual->args.items[i])) return false;
        }
        if (pack_index == SIZE_MAX) return true;
        for (size_t i = fixed; i < actual->args.len; ++i) {
            if (generic && !grove_sema_generic_constraint_ok(scope, generic, actual->args.items[i])) return false;
        }
        return true;
    }
    if (pattern->kind == TYPE_ARRAY) {
        if (actual->kind != TYPE_ARRAY) return false;
        if (!pattern->length_is_const_param && pattern->length != actual->length) return false;
        if (pattern->elem && (pattern->elem->kind == TYPE_NAMED || pattern->elem->kind == TYPE_GENERIC) &&
            generic && grove_str_eq(pattern->elem->name, generic->name))
            return grove_sema_generic_constraint_ok(scope, generic, actual->elem);
        return grove_sema_type_same(pattern->elem, actual->elem);
    }
    return false;
}

bool grove_sema_trait_impl_applies(Scope *scope, GroveAst *impl, GroveType *actual) {
    if (!scope || !impl || impl->kind != AST_TRAIT_IMPL || impl->is_invalid || !impl->type || !actual) return false;
    Scope definition = trait_impl_definition_scope(scope, impl);
    GroveAst *generic = grove_sema_trait_impl_generic_param(impl);
    if (impl->type->kind == TYPE_TUPLE || impl->type->kind == TYPE_ARRAY)
        return trait_structural_pattern_matches(&definition, impl, impl->type, actual);
    /* Explicit `impl<T, ...>` declarations use the same generic unifier as
       function calls. This makes Result<T, E>-style implementations real
       receiver patterns instead of treating their written names as concrete
       types. */
    if (impl->int_value != 0) {
        InferCtx infer = {0};
        grove_sema_infer_ctx_init(&infer, scope->c, impl);
        if (grove_sema_unify_generic_type(&infer, impl->type, actual)) return true;
    }
    if (generic) return grove_sema_generic_constraint_ok(&definition, generic, actual);
    if (grove_sema_type_same(actual, impl->type)) return true;
    return grove_sema_type_satisfies_signature(&definition, actual, impl->type);
}

static GroveAst *trait_impl_method(GroveAst *impl, GroveStr method_name) {
    for (size_t i = 0; impl && i < impl->children.len; ++i) {
        GroveAst *method = impl->children.items[i];
        if (method && method->kind == AST_FUNCTION && grove_str_eq(method->name, method_name)) return method;
    }
    return NULL;
}

/* Returns a concrete implementation function when the receiver is already
   concrete.  For a generic receiver constrained by a trait, return the trait
   signature instead; the backend resolves the same registry after generic
   substitution and lowers directly to an ordinary implementation function. */
GroveAst *grove_sema_select_trait_method(Scope *scope, GroveType *receiver, GroveStr method_name,
                                        GroveAst **trait_out, GroveAst **impl_out) {
    if (trait_out) *trait_out = NULL;
    if (impl_out) *impl_out = NULL;
    if (!scope || !receiver) return NULL;

    GroveAst *best = NULL;
    GroveAst *best_trait = NULL;
    GroveAst *best_impl = NULL;
    for (size_t mi = 0; mi < scope->c->modules.len; ++mi) {
        GroveAst *module = scope->c->modules.items[mi];
        for (size_t i = 0; module && i < module->children.len; ++i) {
            GroveAst *impl = module->children.items[i];
            if (!impl || impl->kind != AST_TRAIT_IMPL || impl->is_invalid || !grove_sema_decl_visible_from(scope, impl)) continue;
            GroveAst *trait = grove_sema_find_trait_decl_visible(scope, impl->name);
            if (!trait || !grove_sema_find_trait_method(trait, method_name)) continue;
            GroveAst *method = trait_impl_method(impl, method_name);
            if (!method || !grove_sema_trait_impl_applies(scope, impl, receiver)) continue;
            if (best) return NULL; /* coherence validation reports the source overlap; do not pick by order */
            best = method;
            best_trait = trait;
            best_impl = impl;
        }
    }
    if (best) {
        if (trait_out) *trait_out = best_trait;
        if (impl_out) *impl_out = best_impl;
        return best;
    }

    GroveAst *generic = grove_sema_generic_param_for_type(scope, receiver);
    if (!generic) return NULL;
    for (size_t mi = 0; mi < scope->c->modules.len; ++mi) {
        GroveAst *module = scope->c->modules.items[mi];
        for (size_t i = 0; module && i < module->children.len; ++i) {
            GroveAst *trait = module->children.items[i];
            if (!trait || trait->kind != AST_TRAIT || !grove_sema_decl_visible_from(scope, trait)) continue;
            GroveAst *method = grove_sema_find_trait_method(trait, method_name);
            if (!method || !generic_param_has_direct_bound(scope, generic, trait->name)) continue;
            if (best) return NULL;
            best = method;
            best_trait = trait;
        }
    }
    if (best) {
        if (trait_out) *trait_out = best_trait;
        return best;
    }
    return NULL;
}

static bool trait_bound_exists(Scope *scope, GroveType *bound) {
    if (!bound) return true;
    /* A type signature is a pattern in a generic bound.  Its own generic
       variables are intentionally left open here, so `T: Pointer` matches
       every pointer rather than requiring an invented concrete `Pointer<U8>`. */
    if ((bound->kind == TYPE_NAMED || bound->kind == TYPE_GENERIC) &&
        grove_sema_find_type_signature_decl(scope, bound->name)) return true;
    if (grove_sema_type_exists(scope, bound)) return true;
    return (bound->kind == TYPE_NAMED || bound->kind == TYPE_GENERIC) &&
           grove_sema_find_trait_decl_visible(scope, bound->name) != NULL;
}

static GroveAst *trait_assoc_decl(GroveAst *owner, GroveStr name) {
    for (size_t i = 0; owner && i < owner->children.len; ++i) {
        GroveAst *item = owner->children.items[i];
        if (item && item->kind == AST_TYPE_SIGNATURE && item->is_associated_type &&
            grove_str_eq(item->name, name)) return item;
    }
    return NULL;
}

static GroveType *trait_assoc_value_type(GroveAst *impl, GroveStr name) {
    GroveAst *assoc = trait_assoc_decl(impl, name);
    if (!assoc) return NULL;
    for (size_t i = 0; i < assoc->children.len; ++i) {
        GroveAst *alt = assoc->children.items[i];
        if (alt && alt->kind == AST_PARAM && alt->type) return alt->type;
    }
    return NULL;
}

static bool trait_projection_name(GroveStr name, GroveStr *assoc_out) {
    static const char self_prefix[] = "Self:";
    if (!name.data || name.len <= sizeof(self_prefix) - 1 ||
        memcmp(name.data, self_prefix, sizeof(self_prefix) - 1) != 0) return false;
    if (assoc_out) {
        assoc_out->data = name.data + sizeof(self_prefix) - 1;
        assoc_out->len = name.len - (sizeof(self_prefix) - 1);
    }
    return true;
}

/* Compare a trait signature to an implementation structurally. `Self` and
   `Self:Associated` are projection forms owned by the trait protocol; their
   implementation-side meaning comes from the associated type assignment, not
   from a library type or a fixed spelling such as Result/Option. */
static GroveType *trait_impl_generic_argument(GroveAst *impl, GroveStr name) {
    if (!impl || !impl->trait_type || !impl->trait_type->decl) return NULL;
    GroveAst *trait = impl->trait_type->decl;
    size_t index = 0;
    if (!grove_sema_is_generic_param_name(trait, name, &index)) return NULL;
    if (index >= impl->trait_type->args.len) return NULL;
    return impl->trait_type->args.items[index];
}

static bool trait_signature_type_matches(GroveType *required, GroveType *provided, GroveAst *impl) {
    if (!required || !provided) return required == provided;
    /* A generic on the trait declaration belongs to the trait contract, not
       to the implementation receiver. Bind it from `impl Trait<...> for`.
       This is what makes FromResidual<R>::from_residual(R) validate without
       teaching the checker any concrete residual type. */
    if (required->kind == TYPE_NAMED || required->kind == TYPE_GENERIC) {
        GroveType *argument = trait_impl_generic_argument(impl, required->name);
        if (argument) return trait_signature_type_matches(argument, provided, impl);
    }
    if (grove_sema_type_is_named(required, "Self")) {
        if (grove_sema_type_is_named(provided, "Self")) return true;
        if (impl && impl->type && grove_sema_type_same(provided, impl->type)) return true;
        return false;
    }
    GroveStr assoc = {0};
    if ((required->kind == TYPE_NAMED || required->kind == TYPE_GENERIC) &&
        trait_projection_name(required->name, &assoc)) {
        GroveType *value = trait_assoc_value_type(impl, assoc);
        return value && trait_signature_type_matches(value, provided, impl);
    }
    if (required->kind != provided->kind || !grove_str_eq(required->name, provided->name) ||
        required->args.len != provided->args.len) return false;
    if (required->kind == TYPE_POINTER || required->kind == TYPE_SLICE)
        return trait_signature_type_matches(required->elem, provided->elem, impl);
    if (required->kind == TYPE_ARRAY)
        return required->length == provided->length &&
               trait_signature_type_matches(required->elem, provided->elem, impl);
    if (required->kind == TYPE_FUNCTION &&
        !trait_signature_type_matches(required->elem, provided->elem, impl)) return false;
    for (size_t i = 0; i < required->args.len; ++i)
        if (!trait_signature_type_matches(required->args.items[i], provided->args.items[i], impl)) return false;
    return true;
}

static bool method_signature_matches(GroveAst *required, GroveAst *provided, GroveAst *impl) {
    if (!required || !provided || !grove_str_eq(required->name, provided->name)) return false;
    size_t need = grove_sema_function_value_param_count(required);
    size_t got = grove_sema_function_value_param_count(provided);
    if (need != got) return false;
    bool required_instance = need > 0 && grove_str_eq_c(grove_sema_function_value_param_at(required, 0)->name, "self");
    bool provided_instance = got > 0 && grove_str_eq_c(grove_sema_function_value_param_at(provided, 0)->name, "self");
    if (required_instance != provided_instance) return false;
    if (required_instance) {
        GroveAst *a = grove_sema_function_value_param_at(required, 0);
        GroveAst *b = grove_sema_function_value_param_at(provided, 0);
        if (!a || !b || a->flag != b->flag) return false;
    }
    for (size_t i = required_instance ? 1 : 0; i < need; ++i) {
        GroveAst *a = grove_sema_function_value_param_at(required, i);
        GroveAst *b = grove_sema_function_value_param_at(provided, i);
        if (!a || !b || !trait_signature_type_matches(a->type, b->type, impl)) return false;
    }
    return trait_signature_type_matches(required->type, provided->type, impl);
}

static bool impl_target_is_generic(GroveAst *impl) {
    return grove_sema_trait_impl_generic_param(impl) != NULL;
}

static bool impl_target_is_structural(GroveAst *impl) {
    return impl && impl->type &&
           (impl->type->kind == TYPE_TUPLE || impl->type->kind == TYPE_ARRAY);
}

static GroveAst *trait_impl_const_length_param(GroveAst *impl, GroveStr name) {
    for (size_t i = 0; impl && i < impl->children.len; ++i) {
        GroveAst *node = impl->children.items[i];
        if (grove_sema_is_const_generic_param_node(node) && grove_str_eq(node->name, name))
            return node;
    }
    return NULL;
}

static bool constraint_accepts_primitive(Scope *scope, GroveAst *param, GroveTypeKind kind) {
    GroveType actual = {0}; actual.kind = kind;
    return grove_sema_generic_constraint_ok(scope, param, &actual);
}

static bool generic_targets_overlap(Scope *scope, GroveAst *left, GroveAst *right) {
    /* Two structural aggregate patterns with different outer constructors are
       provably disjoint. Matching shapes remain conservatively overlapping. */
    if (left && right && left->type && right->type &&
        (left->type->kind == TYPE_TUPLE || left->type->kind == TYPE_ARRAY ||
         right->type->kind == TYPE_TUPLE || right->type->kind == TYPE_ARRAY)) {
        return left->type->kind == right->type->kind;
    }
    static const GroveTypeKind primitives[] = {
        TYPE_BOOL,
        TYPE_I8, TYPE_I16, TYPE_I32, TYPE_I64, TYPE_I128,
        TYPE_U8, TYPE_U16, TYPE_U32, TYPE_U64, TYPE_U128, TYPE_USIZE,
        TYPE_F8, TYPE_F16, TYPE_F32, TYPE_F64, TYPE_F128,
    };
    GroveAst *a = grove_sema_trait_impl_generic_param(left);
    GroveAst *b = grove_sema_trait_impl_generic_param(right);
    if (!a || !b) return true;
    for (size_t i = 0; i < sizeof(primitives) / sizeof(primitives[0]); ++i)
        if (constraint_accepts_primitive(scope, a, primitives[i]) && constraint_accepts_primitive(scope, b, primitives[i])) return true;
    /* Existing type-family signatures can be proven disjoint when none of the
       finite primitive representatives matches both. Trait-to-trait bounds,
       however, are open to downstream implementations, so they remain a
       conservative overlap until Grove gains explicit specialization. */
    GroveAst *params[2] = { a, b };
    for (size_t pi = 0; pi < 2; ++pi) {
        GroveAst *p = params[pi];
        GroveType *bounds[64] = {0}; size_t count = 0;
        if (p->type) bounds[count++] = p->type;
        for (size_t i = 0; i < p->children.len && count < 64; ++i) {
            GroveAst *bound = p->children.items[i]; if (bound && bound->type) bounds[count++] = bound->type;
        }
        for (size_t i = 0; i < count; ++i)
            if ((bounds[i]->kind == TYPE_NAMED || bounds[i]->kind == TYPE_GENERIC) &&
                grove_sema_find_trait_decl_visible(scope, bounds[i]->name)) return true;
    }
    return false;
}

static bool generic_bounds_equivalent(GroveAst *left, GroveAst *right) {
    if (!left || !right) return left == right;
    size_t lc = 0, rc = 0;
    GroveType *lb[64] = {0}, *rb[64] = {0};
    if (left->type) lb[lc++] = left->type;
    if (right->type) rb[rc++] = right->type;
    for (size_t i = 0; i < left->children.len && lc < 64; ++i) {
        GroveAst *n = left->children.items[i]; if (n && n->type) lb[lc++] = n->type;
    }
    for (size_t i = 0; i < right->children.len && rc < 64; ++i) {
        GroveAst *n = right->children.items[i]; if (n && n->type) rb[rc++] = n->type;
    }
    if (lc != rc) return false;
    bool consumed[64] = {0};
    for (size_t i = 0; i < lc; ++i) {
        bool found = false;
        for (size_t j = 0; j < rc; ++j) {
            if (!consumed[j] && grove_sema_type_same(lb[i], rb[j])) {
                consumed[j] = true;
                found = true;
                break;
            }
        }
        if (!found) return false;
    }
    return true;
}

static bool trait_structural_targets_equivalent(GroveAst *left, GroveAst *right) {
    if (!left || !right || !left->type || !right->type) return false;
    GroveType *a = left->type;
    GroveType *b = right->type;
    if (a->kind != b->kind) return false;

    if (a->kind == TYPE_TUPLE) {
        if (a->args.len != b->args.len) return false;
        for (size_t i = 0; i < a->args.len; ++i) {
            GroveType *af = a->args.items[i];
            GroveType *bf = b->args.items[i];
            if (!af || !bf || af->is_pack != bf->is_pack) return false;
            /* Binder names are local to their implementation. Their bounds
               are compared by the caller, so `T...` and `U...` have the same
               shape when those bounds are equivalent. */
            if (!af->is_pack && !grove_type_same(af, bf)) return false;
        }
        return true;
    }

    if (a->kind == TYPE_ARRAY) {
        if (a->length_is_const_param != b->length_is_const_param) return false;
        if (!a->length_is_const_param && a->length != b->length) return false;

        GroveAst *ag = grove_sema_trait_impl_generic_param(left);
        GroveAst *bg = grove_sema_trait_impl_generic_param(right);
        bool a_binder = a->elem && ag &&
                        (a->elem->kind == TYPE_NAMED || a->elem->kind == TYPE_GENERIC) &&
                        grove_str_eq(a->elem->name, ag->name);
        bool b_binder = b->elem && bg &&
                        (b->elem->kind == TYPE_NAMED || b->elem->kind == TYPE_GENERIC) &&
                        grove_str_eq(b->elem->name, bg->name);
        if (a_binder || b_binder) return a_binder && b_binder;
        return grove_type_same(a->elem, b->elem);
    }

    return false;
}

/* A non-structural generic can overlap a structural implementation only if
   each of its bounds can admit that aggregate constructor. Trait bounds are
   open (downstream code may implement them for an aggregate); finite type
   signatures are inspected structurally. */
static bool type_pattern_may_accept_structural(Scope *scope, GroveType *pattern,
                                                GroveTypeKind kind) {
    if (!pattern) return true;
    if (pattern->kind == kind) return true;
    if ((pattern->kind == TYPE_NAMED || pattern->kind == TYPE_GENERIC)) {
        if (grove_sema_find_trait_decl_visible(scope, pattern->name)) return true;
        GroveAst *signature = grove_sema_find_type_signature_decl(scope, pattern->name);
        if (!signature) return false;
        for (size_t i = 0; i < signature->children.len; ++i) {
            GroveAst *alt = signature->children.items[i];
            if (!alt || alt->kind != AST_PARAM || alt->is_const || !alt->type) continue;
            if (type_pattern_may_accept_structural(scope, alt->type, kind)) return true;
        }
    }
    return false;
}

static bool generic_target_may_accept_structural(Scope *scope, GroveAst *generic,
                                                  GroveTypeKind kind) {
    if (!generic) return true;
    if (generic->type && !type_pattern_may_accept_structural(scope, generic->type, kind))
        return false;
    for (size_t i = 0; i < generic->children.len; ++i) {
        GroveAst *bound = generic->children.items[i];
        if (bound && bound->type &&
            !type_pattern_may_accept_structural(scope, bound->type, kind))
            return false;
    }
    return true;
}

static bool trait_impls_duplicate(GroveAst *left, GroveAst *right) {
    if (!left || !right || !grove_str_eq(left->name, right->name)) return false;
    bool lg = impl_target_is_generic(left);
    bool rg = impl_target_is_generic(right);
    if (lg != rg) return false;

    bool ls = impl_target_is_structural(left);
    bool rs = impl_target_is_structural(right);
    if (ls || rs) {
        if (!ls || !rs || !trait_structural_targets_equivalent(left, right)) return false;
    } else if (!lg) {
        return grove_sema_type_same(left->type, right->type);
    }

    return generic_bounds_equivalent(grove_sema_trait_impl_generic_param(left),
                                     grove_sema_trait_impl_generic_param(right));
}

static bool trait_impls_overlap(Scope *scope, GroveAst *left, GroveAst *right) {
    if (!left || !right || !grove_str_eq(left->name, right->name)) return false;
    bool lg = impl_target_is_generic(left);
    bool rg = impl_target_is_generic(right);
    bool ls = impl_target_is_structural(left);
    bool rs = impl_target_is_structural(right);

    if (!lg && !rg) return grove_sema_type_same(left->type, right->type);

    /* Preserve normal concrete-vs-generic coherence first. Structural targets
       are still generic implementations, and `trait_impl_applies` already
       knows how to match a concrete tuple/array against their pattern. */
    if (lg && !rg) return grove_sema_trait_impl_applies(scope, left, right->type);
    if (!lg && rg) return grove_sema_trait_impl_applies(scope, right, left->type);

    if (ls && rs) {
        /* Different aggregate constructors cannot share a receiver. Matching
           constructors remain conservatively overlapping until Grove adds
           specialization/disjointness annotations. */
        return left->type->kind == right->type->kind;
    }

    if (ls)
        return generic_target_may_accept_structural(
            scope, grove_sema_trait_impl_generic_param(right), left->type->kind);
    if (rs)
        return generic_target_may_accept_structural(
            scope, grove_sema_trait_impl_generic_param(left), right->type->kind);

    return generic_targets_overlap(scope, left, right);
}

static void validate_trait_decl(Scope *scope, GroveAst *trait) {
    for (size_t i = 0; trait && i < trait->children.len; ++i) {
        GroveAst *method = trait->children.items[i];
        if (!method || method->kind != AST_TRAIT_METHOD) continue;
        if (method->a) grove_diag(scope->c, GROVE_DIAG_ERROR, "E276", method->span,
                                  "implement the method with `impl Trait for Type`", "trait methods cannot have bodies");
        GroveAst *self = grove_sema_function_value_param_at(method, 0);
        /* A trait method may be instance-dispatched (`self` first) or static.
           Static requirements are necessary for protocol constructors such as
           FromResidual::from_residual and are checked by the same signature
           validator as instance methods. */
        if (self && grove_str_eq_c(self->name, "self") && !self->flag)
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E276", self->span,
                       "write self or &self as the receiver", "invalid trait receiver");
        for (size_t j = 0; j < i; ++j) {
            GroveAst *prior = trait->children.items[j];
            if (prior && prior->kind == AST_TRAIT_METHOD && grove_str_eq(prior->name, method->name))
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E276", method->span,
                           "give each trait method a unique name", "duplicate method '%.*s' in trait '%.*s'", (int)method->name.len, method->name.data, (int)trait->name.len, trait->name.data);
        }
    }
}

static void validate_trait_impl(Scope *scope, GroveAst *impl) {
    if (!impl || impl->is_invalid) return;
    GroveAst *trait = grove_sema_find_trait_decl_visible(scope, impl->name);
    if (!trait) {
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E277", impl->span,
                   "declare or import the trait before implementing it", "unknown trait '%.*s'", (int)impl->name.len, impl->name.data);
        return;
    }
    if (impl->trait_type) impl->trait_type->decl = trait;
    /* Trait generic arguments are part of the implementation identity. */
    if (trait->children.len || impl->trait_type) {
        size_t expected_args = grove_sema_generic_param_count(trait);
        size_t actual_args = impl->trait_type ? impl->trait_type->args.len : 0;
        if (expected_args != actual_args) {
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E277", impl->span,
                       "supply the trait generic arguments declared by its contract",
                       "trait '%.*s' expects %zu generic argument%s, got %zu",
                       (int)trait->name.len, trait->name.data, expected_args,
                       expected_args == 1 ? "" : "s", actual_args);
        }
    }
    GroveAst *generic = grove_sema_trait_impl_generic_param(impl);
    if (impl->type && impl->type->kind == TYPE_TUPLE) {
        for (size_t i = 0; i < impl->type->args.len; ++i) {
            GroveType *field = impl->type->args.items[i];
            if (field && field->is_pack && i + 1 != impl->type->args.len)
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E279", impl->span,
                           "place a type pack only at the end of a tuple pattern",
                           "type pack `%.*s...` must be the final tuple field", (int)field->name.len, field->name.data);
        }
    }
    if (impl->type && impl->type->kind == TYPE_ARRAY && impl->type->length_is_const_param &&
        !trait_impl_const_length_param(impl, impl->type->length_param)) {
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E279", impl->span,
                   "use an in-scope `const N` length parameter", "invalid fixed-array const parameter");
    }
    if (generic) {
        if (!impl->type)
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E277", impl->span,
                       "write a concrete type or a bounded generic target", "invalid generic trait implementation target");
        if (generic->type && !trait_bound_exists(scope, generic->type))
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E277", generic->span,
                       "use an existing type signature or trait as a bound", "unknown implementation bound");
        for (size_t i = 0; i < generic->children.len; ++i) {
            GroveAst *bound = generic->children.items[i];
            if (bound && bound->type && !trait_bound_exists(scope, bound->type))
                grove_diag(scope->c, GROVE_DIAG_ERROR, "E277", bound->span,
                           "use an existing type signature or trait as a bound", "unknown implementation bound");
        }
    } else if (!grove_sema_type_exists(scope, impl->type)) {
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E277", impl->span,
                   "implement the trait for a declared type", "invalid trait implementation target");
    }

    for (size_t ti = 0; ti < trait->children.len; ++ti) {
        GroveAst *required_assoc = trait->children.items[ti];
        if (!required_assoc || required_assoc->kind != AST_TYPE_SIGNATURE || !required_assoc->is_associated_type) continue;
        GroveAst *provided_assoc = trait_assoc_decl(impl, required_assoc->name);
        if (!provided_assoc || !trait_assoc_value_type(impl, required_assoc->name)) {
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E277", impl->span,
                       "assign every associated type declared by the trait",
                       "implementation of trait '%.*s' is missing associated type '%.*s'",
                       (int)trait->name.len, trait->name.data,
                       (int)required_assoc->name.len, required_assoc->name.data);
        }
    }
    for (size_t ti = 0; ti < trait->children.len; ++ti) {
        GroveAst *required = trait->children.items[ti];
        if (!required || required->kind != AST_TRAIT_METHOD) continue;
        GroveAst *provided = trait_impl_method(impl, required->name);
        if (!provided) {
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E277", impl->span,
                       "implement every required trait method", "implementation of trait '%.*s' is missing method '%.*s'", (int)trait->name.len, trait->name.data, (int)required->name.len, required->name.data);
            continue;
        }
        grove_sema_ensure_implicit_method_param_types(scope, provided);
        if (!method_signature_matches(required, provided, impl))
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E277", provided->span,
                       "match the trait method receiver, parameters, and return type", "method '%.*s' does not match trait '%.*s'", (int)provided->name.len, provided->name.data, (int)trait->name.len, trait->name.data);
    }
    for (size_t i = 0; i < impl->children.len; ++i) {
        GroveAst *assoc = impl->children.items[i];
        if (!assoc || assoc->kind != AST_TYPE_SIGNATURE || !assoc->is_associated_type) continue;
        if (!trait_assoc_decl(trait, assoc->name))
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E277", assoc->span,
                       "declare associated types in the trait before assigning them",
                       "associated type '%.*s' is not declared by trait '%.*s'",
                       (int)assoc->name.len, assoc->name.data,
                       (int)trait->name.len, trait->name.data);
    }
    for (size_t i = 0; i < impl->children.len; ++i) {
        GroveAst *method = impl->children.items[i];
        if (!method || method->kind != AST_FUNCTION) continue;
        if (!grove_sema_find_trait_method(trait, method->name))
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E277", method->span,
                       "only implement methods declared by the trait", "method '%.*s' is not declared by trait '%.*s'", (int)method->name.len, method->name.data, (int)trait->name.len, trait->name.data);
    }
}

void grove_sema_validate_traits(Scope *scope) {
    if (!scope) return;
    for (size_t mi = 0; mi < scope->c->modules.len; ++mi) {
        GroveAst *module = scope->c->modules.items[mi];
        /* Private traits and implementations are visible to their own module.
           Validation therefore uses the declaration module as the lexical
           visibility root rather than whichever source file triggered sema. */
        Scope local = { scope->c, {0}, NULL, NULL, {0}, {0}, scope->strict, module, 0 };

        /* Trait validation needs the same lexical type/trait visibility as a
           regular semantic pass.  In particular, core implementations such
           as `impl Display for T: UnsignedInteger` obtain their bounds from
           explicit imports.  A bare per-module scope made those bounds look
           undeclared and produced misleading E277/E211 cascades. */
        if (module && !module->flag) grove_sema_seed_core_prelude(&local);
        for (size_t i = 0; module && i < module->children.len; ++i) {
            GroveAst *node = module->children.items[i];
            if (!node || node->is_local) continue;
            if (node->kind == AST_USE) grove_sema_define_use_import(&local, node);
            if (node->kind == AST_STRUCT || node->kind == AST_DATA ||
                node->kind == AST_ENUM || node->kind == AST_TYPE_SIGNATURE ||
                node->kind == AST_TRAIT)
                grove_sema_define(&local, node, true);
        }
        for (size_t i = 0; module && i < module->children.len; ++i) {
            GroveAst *node = module->children.items[i];
            if (!node || node->kind != AST_TRAIT_IMPL) continue;
            /* Explicit `impl<T, ...>` parameters are lexical declarations of
               the implementation itself. They must be visible while the
               receiver, trait arguments, associated types, and method
               signatures are checked; otherwise `impl<T> Trait for Box<T>`
               is incorrectly rejected as an unknown concrete type. */
            Scope impl_scope = { scope->c, {0}, &local, NULL, node->name,
                                 {0}, local.strict, module, 0 };
            for (size_t j = 0; j < node->children.len; ++j) {
                GroveAst *entry = node->children.items[j];
                if (grove_sema_is_scope_generic_param_node(entry))
                    grove_sema_define(&impl_scope, entry, true);
            }
            validate_trait_impl(&impl_scope, node);
            grove_vec_free(&impl_scope.syms);
        }
        for (size_t i = 0; module && i < module->children.len; ++i) {
            GroveAst *node = module->children.items[i];
            if (node && node->kind == AST_TRAIT) validate_trait_decl(&local, node);
        }
        grove_vec_free(&local.syms);
    }
    for (size_t ami = 0; ami < scope->c->modules.len; ++ami) {
        GroveAst *am = scope->c->modules.items[ami];
        for (size_t ai = 0; am && ai < am->children.len; ++ai) {
            GroveAst *left = am->children.items[ai];
            if (!left || left->kind != AST_TRAIT_IMPL || left->is_invalid) continue;
            for (size_t bmi = ami; bmi < scope->c->modules.len; ++bmi) {
                GroveAst *bm = scope->c->modules.items[bmi];
                size_t begin = bmi == ami ? ai + 1 : 0;
                for (size_t bi = begin; bm && bi < bm->children.len; ++bi) {
                    GroveAst *right = bm->children.items[bi];
                    if (!right || right->kind != AST_TRAIT_IMPL || right->is_invalid) continue;
                    if (trait_impls_duplicate(left, right)) {
                        grove_diag(scope->c, GROVE_DIAG_ERROR, "E278", right->span,
                                   "keep exactly one implementation for this trait target", "duplicate implementation of trait '%.*s'", (int)right->name.len, right->name.data);
                        continue;
                    }
                    if (!trait_impls_overlap(scope, left, right)) continue;
                    grove_diag(scope->c, GROVE_DIAG_ERROR, "E278", right->span,
                               "remove one implementation or make the target bounds disjoint", "overlapping implementations of trait '%.*s'", (int)right->name.len, right->name.data);
                }
            }
        }
    }
}
