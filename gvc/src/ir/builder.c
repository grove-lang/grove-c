#include "ir_internal.h"

static GroveStr grove_ir_symbol_for(GroveCompiler *compiler, GroveAst *function) {
    const char *module = function->span.path ? function->span.path : "module";
    size_t module_len = strlen(module);
    size_t name_len = function->name.len;
    char *symbol = grove_arena_alloc(&compiler->arena, module_len + name_len + 3, 1);
    memcpy(symbol, module, module_len);
    symbol[module_len] = ':';
    symbol[module_len + 1] = ':';
    memcpy(symbol + module_len + 2, function->name.data, name_len);
    symbol[module_len + name_len + 2] = 0;
    return (GroveStr){ symbol, module_len + name_len + 2 };
}

bool grove_ir_build(GroveCompiler *compiler, GroveAst *root, GroveIrModule *out_module) {
    grove_ir_module_init(out_module, root);
    for (size_t module_index = 0; module_index < compiler->modules.len; ++module_index) {
        GroveAst *module = compiler->modules.items[module_index];
        for (size_t item_index = 0; item_index < module->children.len; ++item_index) {
            GroveAst *item = module->children.items[item_index];
            if (item->kind == AST_FUNCTION && !item->is_local) {
                GroveIrFunction *function = grove_arena_alloc(&compiler->arena, sizeof(*function), _Alignof(GroveIrFunction));
                *function = (GroveIrFunction){
                    .symbol = grove_ir_symbol_for(compiler, item),
                    .source_decl = item,
                    .body = item->a,
                    .return_type = item->type,
                    .is_entry = item == root || grove_str_eq_c(item->name, "main"),
                    .is_export = item->is_export,
                };
                grove_vec_push(&out_module->functions, function);
            } else if (item->kind == AST_VAR && item->is_const) {
                grove_vec_push(&out_module->globals, item);
            }
        }
    }
    return true;
}
