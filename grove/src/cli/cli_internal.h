#ifndef GROVE_CLI_INTERNAL_H
#define GROVE_CLI_INTERNAL_H

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#define _POSIX_C_SOURCE 200809L

#include <grove/frontend/frontend.h>
#ifdef GROVE_HAS_SERVER
#include <grove/server/server.h>
#endif

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

#ifndef GROVE_VERSION
#define GROVE_VERSION "1.0.0 Beta"
#endif




extern bool grove_cli_color_enabled;

bool cli_has_no_color(int argc, char **argv);
void cli_color(FILE *out, const char *style);
void cli_reset(FILE *out);
void cli_heading(FILE *out, const char *text);
void cli_command(FILE *out, const char *name, const char *description);
void cli_option(FILE *out, const char *name, const char *description);
void print_help(void);
void print_command_help(const char *command);
void die_usage(const char *message);

bool file_exists(const char *path);
bool is_dir(const char *path);
bool ends_with(const char *text, const char *suffix);
char *join2(const char *left, const char *right);
char *parent_dup(const char *path);
bool mkdir_p(const char *path);
bool write_new_file(const char *path, const char *content);
bool remove_tree(const char *path);
char *host_target(void);
char *grove_home_under_prefix(const char *prefix);
char *grove_home(void);
char *find_gvc(void);
int run_argv(char *const argv[], bool replace);
char *cwd_dup(void);


bool has_option(int argc, char **argv, const char *short_name, const char *long_name);
const char *option_value(int argc, char **argv, const char *short_name, const char *long_name);
bool profile_release(int argc, char **argv);
char *source_output_default(const char *file);
int invoke_gvc(const char *mode, int argc, char **argv, const char *input, const char *forced_output);

void pretty_color(bool enabled, const char *style);
void pretty_reset(bool enabled);
char *protocol_unescape(const char *text);
const char *pretty_token_style(const char *klass);
int split_protocol_fields(char *line, char **fields, int max_fields);
void pretty_print_tokens(const char *path, const char *raw, bool color);
void pretty_print_ast(const char *path, const char *raw, bool color);
void pretty_print_macros(const char *path, const char *raw, bool color);
void pretty_print_imports(const char *path, const char *raw, bool color);
int invoke_gvc_capture(const char *mode, int argc, char **argv, const char *input, char **captured);
int command_inspect_frontend(const char *command, int argc, char **argv);

int compile_file_mode(const char *mode, int argc, char **argv, bool run_after);

#endif
