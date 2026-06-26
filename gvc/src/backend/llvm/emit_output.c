#include "llvm_internal.h"
#include <grove/support/process.h>

#include <errno.h>
#include <unistd.h>

char *grove_llvm_global_const_name(Gen *g, GroveAst *v) {
    if (v->abi.data && grove_str_eq_c(v->abi, "C")) return grove_arena_strndup(&g->c->arena, v->name.data, v->name.len);
    char buf[512];
    snprintf(buf, sizeof(buf), "V_const_%.*s", (int)v->name.len, v->name.data);
    return grove_arena_strndup(&g->c->arena, buf, strlen(buf));
}

LLVMValueRef grove_llvm_const_init_value(Gen *g, GroveAst *e, GroveType *bt, const char *base_name) {
    if (!e) return NULL;
    if (!bt) bt = grove_llvm_expr_type(g, e);
    if (!bt) return NULL;
    if (e->kind == AST_INT) return LLVMConstInt(grove_llvm_llvm_type(g, bt), e->int_value, true);
    if (e->kind == AST_FLOAT) return LLVMConstReal(grove_llvm_llvm_type(g, bt), e->float_value);
    if (e->kind == AST_BOOL) return LLVMConstInt(grove_llvm_llvm_type(g, bt), e->flag ? 1 : 0, false);
    if (e->kind == AST_STRING && grove_llvm_type_is_slice_u8(bt)) {
        char *arr_name = grove_arena_alloc(&g->c->arena, strlen(base_name) + 8, _Alignof(char));
        sprintf(arr_name, "%s.bytes", base_name);
        LLVMValueRef bytes = LLVMAddGlobal(g->mod, LLVMArrayType(LLVMInt8TypeInContext(g->ctx), (unsigned)e->name.len), arr_name);
        LLVMSetLinkage(bytes, LLVMPrivateLinkage);
        LLVMSetGlobalConstant(bytes, true);
        LLVMSetInitializer(bytes, LLVMConstStringInContext(g->ctx, e->name.data, (unsigned)e->name.len, true));
        LLVMValueRef fields[2];
        fields[0] = LLVMConstPointerCast(bytes, LLVMPointerTypeInContext(g->ctx, 0));
        fields[1] = LLVMConstInt(LLVMInt64TypeInContext(g->ctx), e->name.len, false);
        return LLVMConstNamedStruct(grove_llvm_llvm_type(g, bt), fields, 2);
    }
    if (e->kind == AST_ARRAY_LITERAL) {
        GroveType *elem = bt->kind == TYPE_SLICE ? bt->elem : (bt->kind == TYPE_POINTER ? bt->elem : NULL);
        if (!elem && e->children.len) elem = grove_llvm_expr_type(g, e->children.items[0]);
        if (!elem) return NULL;
        LLVMTypeRef elemty = grove_llvm_llvm_type(g, elem);
        LLVMValueRef *vals = e->children.len ? malloc(sizeof(LLVMValueRef) * e->children.len) : NULL;
        for (size_t i = 0; i < e->children.len; ++i) vals[i] = grove_llvm_const_init_value(g, e->children.items[i], elem, base_name);
        LLVMValueRef arr = LLVMConstArray(elemty, vals, (unsigned)e->children.len);
        free(vals);
        return arr;
    }
    return NULL;
}

void grove_llvm_emit_exported_const(Gen *g, GroveAst *v) {
    if (!v || v->kind != AST_VAR || !v->is_const || !v->is_export) return;
    char *name = grove_llvm_global_const_name(g, v);
    GroveType *bt = v->type ? v->type : grove_llvm_expr_type(g, v->a);
    if (!bt) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E540", v->span, "exported constants need a known type", "cannot export const '%.*s'", (int)v->name.len, v->name.data);
        return;
    }
    LLVMValueRef init = grove_llvm_const_init_value(g, v->a, bt, name);
    if (!init) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E528", v->span, "supported exported const initializers are integers, bools, strings, and integer arrays", "unsupported exported const '%.*s' in backend", (int)v->name.len, v->name.data);
        return;
    }
    LLVMTypeRef gty = LLVMTypeOf(init);
    LLVMValueRef glob = LLVMAddGlobal(g->mod, gty, name);
    LLVMSetLinkage(glob, LLVMExternalLinkage);
    LLVMSetGlobalConstant(glob, true);
    LLVMSetInitializer(glob, init);
}

void grove_llvm_dump_backend_ir(GroveCompiler *c, const char *input_path, const char *ir) {
    if (c->cfg.color) printf("\033[1;95mir\033[0m \033[1;37m%s\033[0m\n\n", input_path ? input_path : "<input>");
    else printf("ir %s\n\n", input_path ? input_path : "<input>");
    const char *line = ir ? ir : "";
    while (*line) {
        const char *end = strchr(line, '\n');
        size_t n = end ? (size_t)(end - line) : strlen(line);
        const char *style = "";
        if (c->cfg.color) {
            if (n >= 7 && strncmp(line, "define ", 7) == 0) style = "\033[1;36m";
            else if (n >= 8 && strncmp(line, "declare ", 8) == 0) style = "\033[1;34m";
            else if (n && line[n - 1] == ':') style = "\033[1;33m";
            else if (n && line[0] == ';') style = "\033[2;37m";
            else if (n && line[0] == '@') style = "\033[1;35m";
            else style = "\033[0;37m";
            fputs(style, stdout);
        }
        printf("%.*s", (int)n, line);
        if (c->cfg.color) fputs("\033[0m", stdout);
        fputc('\n', stdout);
        if (!end) break;
        line = end + 1;
    }
}

static bool grove_llvm_emit_object(Gen *g, const char *path) {
    if (!g->target.assembler || !*g->target.assembler) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E511", (GroveSpan){0},
                   "install a complete target pack with TARGET.conf",
                   "selected target has no declared assembler");
        return false;
    }
    size_t length = strlen(path) + sizeof(".grove-asm-XXXXXX");
    char *assembly_path = malloc(length);
    if (!assembly_path) abort();
    snprintf(assembly_path, length, "%s.grove-asm-XXXXXX", path);
    int descriptor = mkstemp(assembly_path);
    if (descriptor < 0) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E511", (GroveSpan){0},
                   "choose an output directory that is writable",
                   "cannot create temporary assembly beside '%s': %s", path, strerror(errno));
        free(assembly_path);
        return false;
    }
    close(descriptor);

    char *error = NULL;
    if (LLVMTargetMachineEmitToFile(g->tm, g->mod, assembly_path, LLVMAssemblyFile, &error)) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E510", (GroveSpan){0},
                   error ? error : "LLVM could not emit target assembly",
                   "cannot emit target assembly '%s'", assembly_path);
        if (error) LLVMDisposeMessage(error);
        unlink(assembly_path);
        free(assembly_path);
        return false;
    }

    int result = grove_process_assemble(&g->target, assembly_path, path);
    unlink(assembly_path);
    free(assembly_path);
    if (result != 0) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E511", (GroveSpan){0},
                   "inspect the selected target assembler and its TARGET.conf arguments",
                   "target assembler '%s' could not produce '%s'", g->target.assembler, path);
        return false;
    }
    return true;
}

bool grove_llvm_emit_file(Gen *g, GroveOutputKind out, const char *path) {
    char *error = NULL;
    if (out == GROVE_OUT_LLVM_IR) {
        if (LLVMPrintModuleToFile(g->mod, path, &error)) {
            grove_diag(g->c, GROVE_DIAG_ERROR, "E510", (GroveSpan){0}, error ? error : "write failed", "cannot write LLVM IR file '%s'", path);
            if (error) LLVMDisposeMessage(error);
            return false;
        }
        return true;
    }
    return grove_llvm_emit_object(g, path);
}
