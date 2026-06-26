#ifndef GROVE_CLI_HELP_H
#define GROVE_CLI_HELP_H

#include <stdio.h>

typedef struct GroveCompiler GroveCompiler;

void grove_cli_print_help(GroveCompiler *compiler, FILE *out);
void grove_cli_print_command_help(GroveCompiler *compiler, const char *command, const char *query);

#endif
