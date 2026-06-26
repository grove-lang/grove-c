#ifndef GROVE_MODULE_INTERNAL_H
#define GROVE_MODULE_INTERNAL_H

#include <grove/ast/ast.h>
#include <grove/diag/diag.h>
#include <grove/driver/session.h>
#include <grove/lex/lexer.h>
#include <grove/module/import.h>
#include <grove/module/module.h>
#include <grove/module/report.h>
#include <grove/parse/parser.h>
#include <grove/source/file.h>
#include <grove/support/arena.h>
#include <grove/support/path.h>
#include <grove/support/vec.h>

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct GroveModuleCandidate {
    char *path;
    bool is_core;
    bool symbol_import;
} GroveModuleCandidate;

bool grove_module_starts_with(const char *s, const char *prefix);
char *grove_module_canonical_existing(const char *path);
char *grove_module_use_to_rel(GroveStr use);
GroveAst *grove_module_find_module(GroveCompiler *c, const char *canon);
bool grove_module_load_module_path(GroveCompiler *c, const char *path, bool is_core, bool is_prelude);
bool grove_module_push_candidate(GroveCompiler *c, GroveVec *candidates, const char *path, bool is_core, bool symbol_import);
void grove_module_free_candidates(GroveVec *candidates);
char *grove_module_dirname_dup(const char *path);
GroveStr grove_module_str_prefix(GroveStr s, size_t n);
bool grove_module_grove_str_starts_with_c(GroveStr s, const char *prefix);
size_t grove_module_last_colon(GroveStr s);
void grove_module_push_use_candidates(GroveCompiler *c, GroveVec *candidates, GroveAst *u, GroveStr use_path, bool symbol_import);
bool grove_module_resolve_one(GroveCompiler *c, GroveAst *u);
bool grove_resolve_modules(GroveCompiler *c, GroveAst *root);
bool grove_load_core(GroveCompiler *c);
bool grove_module_graph_contains(const GroveCompiler *compiler, const GroveAst *module);
bool grove_module_path_is_inside(const char *path, const char *dir);
char *grove_module_module_label_from_path(const char *path, const char *root, const char *prefix);
bool grove_module_text_seen(GroveVec *seen, const char *text);
void grove_module_print_import_entry(GroveCompiler *c, const char *name, const char *path);
void grove_dump_imports(GroveCompiler *c, GroveAst *root);

#endif
