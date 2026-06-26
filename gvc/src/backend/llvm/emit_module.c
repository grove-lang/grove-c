#include "llvm_internal.h"

bool grove_backend_emit(GroveCompiler *c, const GroveIrModule *module) {
    GroveAst *root = module ? module->source_module : NULL;
    if (!module || !root) return false;
    Gen g = {0};
    g.c = c;
    g.ctx = LLVMContextCreate();
    g.mod = LLVMModuleCreateWithNameInContext("grove", g.ctx);
    g.b = LLVMCreateBuilderInContext(g.ctx);
    char *triple = NULL;
    bool ok = true;
    if (!grove_llvm_setup_target(&g, &triple)) { ok = false; goto done; }

    for (size_t mi = 0; mi < c->modules.len; ++mi) {
        GroveAst *m = c->modules.items[mi];
        for (size_t i = 0; i < m->children.len; ++i) {
            GroveAst *item = m->children.items[i];
            if (item->kind == AST_FUNCTION && !item->is_local) grove_llvm_register_function_decl(&g, item);
            else if (item->kind == AST_VAR) grove_llvm_emit_exported_const(&g, item);
        }
    }
    /* Public non-generic functions are roots even when not called by main.
       Generic exports require a concrete instantiation and are therefore only
       emitted through an actual call site. */
    for (size_t i = 0; i < g.function_decls.len; ++i) {
        GroveAst *item = g.function_decls.items[i];
        if (item && item->is_export && grove_llvm_generic_param_count_backend(item) == 0)
            grove_llvm_declare_function_actual(&g, item, NULL);
    }
    bool found_main = false;
    for (size_t i = 0; i < root->children.len; ++i) {
        GroveAst *n = root->children.items[i];
        if (n->kind == AST_FUNCTION && !n->is_local && grove_str_eq_c(n->name, "main")) {
            found_main = true;
            grove_llvm_emit_function(&g, n);
            break;
        }
    }
    if (!found_main && (c->cfg.output == GROVE_OUT_EXE || c->cfg.output == GROVE_OUT_RUN) && !c->cfg.shared) {
        grove_diag(c, GROVE_DIAG_ERROR, "E522", (GroveSpan){0}, "define fun main() -> () or fun main() -> I32 in the root module", "missing entry point");
        ok = false;
        goto done;
    }
    if (c->had_error) { ok = false; goto done; }

    if (!grove_llvm_emit_reachable_functions(&g)) { ok = false; goto done; }
    if (c->had_error) { ok = false; goto done; }
    for (size_t i = 0; i < g.functions.len; ++i) {
        FnSym *fs = g.functions.items[i];
        if (fs && fs->node && fs->node->is_export && !fs->node->is_extern) {
            grove_llvm_emit_function_sym(&g, fs);
            grove_llvm_emit_c_export_wrapper(&g, fs);
        }
    }

    if (!grove_llvm_optimize_module(&g)) { ok = false; goto done; }

    char *err = NULL;
    if (LLVMVerifyModule(g.mod, LLVMReturnStatusAction, &err)) {
        grove_diag(c, GROVE_DIAG_ERROR, "E512", (GroveSpan){0},
                  "this is a compiler bug; the verifier details are included so it can be fixed at the source",
                  "LLVM module verification failed: %s", err ? err : "verification failed");
        if (err) LLVMDisposeMessage(err);
        ok = false;
        goto done;
    }
    if (c->cfg.output == GROVE_OUT_IR_DUMP) {
        char *text = LLVMPrintModuleToString(g.mod);
        grove_llvm_dump_backend_ir(c, c->cfg.input_path, text);
        LLVMDisposeMessage(text);
        goto done;
    }

    const char *out = c->cfg.output_path;
    char *owned = NULL;
    if (!out) {
        if (c->cfg.output == GROVE_OUT_LLVM_IR) owned = grove_path_replace_extension(c->cfg.input_path, ".ll");
        else if (c->cfg.output == GROVE_OUT_OBJECT) owned = grove_path_replace_extension(c->cfg.input_path, ".o");
        else owned = grove_path_replace_extension(c->cfg.input_path, "");
        out = owned;
    }
    if (c->cfg.output == GROVE_OUT_EXE || c->cfg.output == GROVE_OUT_RUN) {
        /* The object is a link intermediate, not a compile artifact.  `-c` is
           the only requested mode that leaves an object at the output path. */
        size_t temp_len = strlen(out) + 64;
        char *obj = malloc(temp_len);
        if (!obj) abort();
        snprintf(obj, temp_len, "%s.grove-link-%ld.o", out, (long)getpid());
        ok = grove_llvm_emit_file(&g, GROVE_OUT_OBJECT, obj);
        if (ok) ok = grove_llvm_link_output(&g, obj, out);
        /* Also remove it when emission or linking failed: it was never a
           user-selected output and must not masquerade as one. */
        unlink(obj);
        free(obj);
    } else {
        ok = grove_llvm_emit_file(&g, c->cfg.output, out);
    }
    free(owned);

done:
    grove_vec_free(&g.const_emission_stack);
    grove_target_spec_dispose(&g.target);
    if (triple) { if (g.triple_needs_free) free(triple); else LLVMDisposeMessage(triple); }
    if (g.tm) LLVMDisposeTargetMachine(g.tm);
    if (g.b) LLVMDisposeBuilder(g.b);
    if (g.mod) LLVMDisposeModule(g.mod);
    if (g.ctx) LLVMContextDispose(g.ctx);
    return ok && !c->had_error;
}
