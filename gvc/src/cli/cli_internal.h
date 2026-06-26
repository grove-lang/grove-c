#ifndef GROVE_CLI_INTERNAL_H
#define GROVE_CLI_INTERNAL_H

#include <grove/ast/dump.h>
#include <grove/backend/backend.h>
#include <grove/cli/cli.h>
#include <grove/cli/help.h>
#include <grove/cli/options.h>
#include <grove/diag/diag.h>
#include <grove/driver/compile.h>
#include <grove/driver/artifact.h>
#include <grove/driver/session.h>
#include <grove/fmt/fmt.h>
#include <grove/ir/dump.h>
#include <grove/lex/lexer.h>
#include <grove/lex/token.h>
#include <grove/module/report.h>
#include <grove/support/fs.h>
#include <grove/support/path.h>
#include <grove/support/vec.h>
#include <grove/version.h>

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

typedef GroveCliAction CliAction;
#define CLI_BUILD GROVE_CLI_BUILD
#define CLI_RUN GROVE_CLI_RUN
#define CLI_CHECK GROVE_CLI_CHECK
#define CLI_COMPILE GROVE_CLI_COMPILE
#define CLI_TOKENS GROVE_CLI_TOKENS
#define CLI_AST GROVE_CLI_AST
#define CLI_MACROS GROVE_CLI_MACROS
#define CLI_IR GROVE_CLI_IR
#define CLI_IMPORTS GROVE_CLI_IMPORTS
#define CLI_FMT GROVE_CLI_FMT
#define CLI_TOOLCHAIN GROVE_CLI_TOOLCHAIN
#define CLI_TARGET GROVE_CLI_TARGET
#define CLI_CACHE GROVE_CLI_CACHE

void grove_cli_color(FILE *out, GroveCompiler *compiler, const char *style);
void grove_cli_reset_color(FILE *out, GroveCompiler *compiler);
void grove_cli_heading(FILE *out, GroveCompiler *compiler, const char *text);
void grove_cli_print_help(GroveCompiler *compiler, FILE *out);
void grove_cli_print_command_help(GroveCompiler *compiler, const char *command, const char *query);

bool grove_cli_setup_toolchain(GroveCompiler *compiler, const char *argv0);
bool grove_cli_reselect_toolchain(GroveCompiler *compiler);

bool grove_cli_ends_with(const char *text, const char *suffix);
bool grove_cli_parse_emit_kind(GroveCompiler *compiler, const char *kind);
int grove_command_toolchain(GroveCompiler *compiler);
int grove_command_target(GroveCompiler *compiler);
int grove_command_cache(GroveCompiler *compiler);
int grove_command_fmt(GroveCompiler *compiler);
int grove_command_build(GroveCompiler *compiler);
int grove_command_run(GroveCompiler *compiler);
int grove_command_check(GroveCompiler *compiler);
int grove_command_prepare_compilation(GroveCompiler *compiler, GroveCliAction action);
int grove_command_compile(GroveCompiler *compiler);
int grove_command_inspect(GroveCompiler *compiler);

#endif
