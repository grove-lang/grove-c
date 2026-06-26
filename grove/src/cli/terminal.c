/* Terminal color and aligned output helpers. */
#include "cli_internal.h"

void cli_color(FILE *out, const char *style) {
    if (grove_cli_color_enabled) fputs(style, out);
}

void cli_reset(FILE *out) {
    if (grove_cli_color_enabled) fputs("\033[0m", out);
}

void cli_heading(FILE *out, const char *text) {
    cli_color(out, "\033[1;95m");
    fputs(text, out);
    cli_reset(out);
}

void cli_command(FILE *out, const char *name, const char *description) {
    cli_color(out, "\033[1;36m");
    fprintf(out, "  %-24s", name);
    cli_reset(out);
    fputs(description, out);
    fputc('\n', out);
}

void cli_option(FILE *out, const char *name, const char *description) {
    cli_color(out, "\033[1;33m");
    fprintf(out, "  %-24s", name);
    cli_reset(out);
    fputs(description, out);
    fputc('\n', out);
}
