#include "ir_internal.h"

static void grove_ir_print_type(const GroveType *type) {
    if (!type) { fputs("()", stdout); return; }
    if (type->name.data) printf("%.*s", (int)type->name.len, type->name.data);
    else printf("type#%d", (int)type->kind);
}

void grove_ir_dump(GroveCompiler *compiler, const GroveIrModule *module, const char *path) {
    bool color = compiler && compiler->cfg.color;
    if (color) printf("\033[1;95mir\033[0m \033[1;37m%s\033[0m\n\n", path ? path : "<input>");
    else printf("ir %s\n\n", path ? path : "<input>");
    fputs("module\n\n", stdout);
    for (size_t i = 0; module && i < module->functions.len; ++i) {
        GroveIrFunction *function = module->functions.items[i];
        if (color) fputs("\033[1;36mfunction\033[0m ", stdout); else fputs("function ", stdout);
        printf("%.*s -> ", (int)function->symbol.len, function->symbol.data);
        grove_ir_print_type(function->return_type);
        fputs("\n\n", stdout);
    }
}
