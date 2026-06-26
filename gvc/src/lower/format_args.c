#include "lower_internal.h"

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

/* The format intrinsic owns literal parsing and construction of ordinary Grove
   AST. Trait lookup, formatting behavior, allocation, padding and rendering
   remain ordinary language/library mechanisms. */

static unsigned grove_format_args_expansion_serial = 1;

typedef enum GroveFormatKind {
    GROVE_FORMAT_DISPLAY,
    GROVE_FORMAT_DEBUG,
    GROVE_FORMAT_LOWER_HEX,
    GROVE_FORMAT_UPPER_HEX,
    GROVE_FORMAT_BINARY,
    GROVE_FORMAT_OCTAL,
    GROVE_FORMAT_POINTER,
    GROVE_FORMAT_FLOAT,
} GroveFormatKind;

typedef enum GroveFormatAlign {
    GROVE_FORMAT_ALIGN_RIGHT = 0,
    GROVE_FORMAT_ALIGN_LEFT = 1,
    GROVE_FORMAT_ALIGN_CENTER = 2,
} GroveFormatAlign;

typedef struct GroveParsedFormatSpec {
    GroveFormatKind kind;
    GroveFormatAlign align;
    unsigned char fill;
    unsigned long long width;
    unsigned long long precision;
    bool has_precision;
    GroveStr source;
} GroveParsedFormatSpec;

static GroveAst *format_new_name(GroveCompiler *c, GroveSpan span, GroveStr name) {
    GroveAst *n = grove_ast(c, AST_NAME, span);
    n->name = name;
    return n;
}

static GroveAst *format_new_expr_stmt(GroveCompiler *c, GroveAst *expr) {
    GroveAst *s = grove_ast(c, AST_EXPR_STMT, expr ? expr->span : (GroveSpan){0});
    s->a = expr;
    return s;
}

static GroveAst *format_new_int(GroveCompiler *c, GroveSpan span, unsigned long long value) {
    GroveAst *n = grove_ast(c, AST_INT, span);
    n->int_value = (long long)value;
    return n;
}

static GroveAst *format_make_call(GroveCompiler *c, GroveAst *callee, GroveVec args, GroveSpan span) {
    GroveAst *call = grove_ast(c, AST_CALL, span);
    call->a = callee;
    call->children = args;
    return call;
}

static GroveAst *format_make_method_call(GroveCompiler *c, GroveAst *base, const char *method, GroveVec args, GroveSpan span) {
    GroveAst *access = grove_ast(c, AST_FIELD_ACCESS, span);
    access->a = base;
    access->name = grove_str(method);
    return format_make_call(c, access, args, span);
}

static GroveAst *format_make_namespace_call(GroveCompiler *c, const char *module,
                                            const char *function, GroveVec args,
                                            GroveSpan span) {
    GroveAst *ns = format_new_name(c, span, grove_str(module));
    /* Namespace syntax is `:`.  Generated format calls deliberately use the
       same AST form as source-level `fmt:write_padded`, so they cannot bypass
       module-path validation or accidentally become field dispatch. */
    GroveAst *access = grove_ast(c, AST_STATIC_ACCESS, span);
    access->a = ns;
    access->name = grove_str(function);
    return format_make_call(c, access, args, span);
}

static GroveAst *format_make_field(GroveCompiler *c, GroveSpan span,
                                   const char *name, GroveAst *value) {
    GroveAst *field = grove_ast(c, AST_FIELD, span);
    field->name = grove_str(name);
    field->a = value;
    return field;
}

static GroveType *macro_named_type(GroveCompiler *c, const char *name, GroveSpan span) {
    GroveType *t = grove_type(c, TYPE_NAMED, span);
    t->name = grove_str(name);
    return t;
}

static GroveType *macro_byte_slice_type(GroveCompiler *c, GroveSpan span) {
    GroveType *slice = grove_type(c, TYPE_SLICE, span);
    slice->elem = grove_type(c, TYPE_U8, span);
    return slice;
}

static GroveType *macro_sink_type(GroveCompiler *c, GroveSpan span) {
    GroveType *fn = grove_type(c, TYPE_FUNCTION, span);
    grove_vec_push(&fn->args, macro_byte_slice_type(c, span));
    fn->elem = grove_type(c, TYPE_UNIT, span);
    return fn;
}

static GroveStr macro_unique_name(GroveCompiler *c, const char *prefix,
                                  unsigned serial, unsigned index) {
    /* Unit-separator is not a legal user identifier byte, keeping generated
       renderer locals hygienic across nested format expansions. */
    char temp[96];
    int n = snprintf(temp, sizeof(temp), "\x1f%s_%u_%u", prefix, serial, index);
    char *out = grove_arena_strndup(&c->arena, temp, (size_t)n);
    return (GroveStr){ out, (size_t)n };
}

static bool format_parse_decimal(GroveCompiler *c, GroveAst *literal,
                                 GroveStr raw, size_t *at,
                                 unsigned long long *out, const char *what) {
    unsigned long long value = 0;
    size_t start = *at;
    while (*at < raw.len && isdigit((unsigned char)raw.data[*at])) {
        unsigned digit = (unsigned)(raw.data[*at] - '0');
        if (value > (unsigned long long)LLONG_MAX / 10ULL ||
            (value == (unsigned long long)LLONG_MAX / 10ULL &&
             digit > (unsigned)((unsigned long long)LLONG_MAX % 10ULL))) {
            grove_diag(c, GROVE_DIAG_ERROR, "E265", literal->span,
                       "use a smaller format width or precision",
                       "%s is too large in format specifier '%.*s'", what,
                       (int)raw.len, raw.data);
            return false;
        }
        value = value * 10ULL + digit;
        (*at)++;
    }
    if (*at == start) return false;
    *out = value;
    return true;
}

static bool format_parse_kind(GroveCompiler *c, GroveAst *literal,
                              GroveStr raw, size_t *at,
                              GroveParsedFormatSpec *out) {
    if (*at == raw.len) return true;
    if (*at + 1 != raw.len) {
        grove_diag(c, GROVE_DIAG_ERROR, "E265", literal->span,
                   "place one type after width/precision: ?, x, X, b, o, p, or f",
                   "invalid format specifier '%.*s'", (int)raw.len, raw.data);
        return false;
    }
    switch (raw.data[*at]) {
        case '?': out->kind = GROVE_FORMAT_DEBUG; break;
        case 'x': out->kind = GROVE_FORMAT_LOWER_HEX; break;
        case 'X': out->kind = GROVE_FORMAT_UPPER_HEX; break;
        case 'b': out->kind = GROVE_FORMAT_BINARY; break;
        case 'o': out->kind = GROVE_FORMAT_OCTAL; break;
        case 'p': out->kind = GROVE_FORMAT_POINTER; break;
        case 'f': out->kind = GROVE_FORMAT_FLOAT; break;
        default:
            grove_diag(c, GROVE_DIAG_ERROR, "E265", literal->span,
                       "use {}, {?}, {x}, {X}, {b}, {o}, {p}, or {f}",
                       "unknown format type '%c'", raw.data[*at]);
            return false;
    }
    (*at)++;
    return true;
}

/* Grammar:
 *   placeholder = [":" format-options] [type]
 *   format-options = [[fill] align] ["0"] [width] ["." precision]
 *   align = '<' | '>' | '^'
 *   type = '?' | 'x' | 'X' | 'b' | 'o' | 'p' | 'f'
 *
 * The parser deliberately has no type table. It creates an ordinary trait
 * call later; semantic analysis diagnoses a mismatched specifier/type. */
static bool macro_parse_one_format_spec(GroveCompiler *c, GroveAst *literal,
                                        GroveStr raw, GroveParsedFormatSpec *out) {
    *out = (GroveParsedFormatSpec){
        .kind = GROVE_FORMAT_DISPLAY,
        .align = GROVE_FORMAT_ALIGN_RIGHT,
        .fill = ' ',
        .width = 0,
        .precision = 0,
        .has_precision = false,
    };
    out->source = raw;
    if (raw.len == 0) return true;

    size_t at = 0;
    if (raw.data[at] != ':') return format_parse_kind(c, literal, raw, &at, out);
    at++;

    if (at + 1 < raw.len &&
        (raw.data[at + 1] == '<' || raw.data[at + 1] == '>' || raw.data[at + 1] == '^')) {
        out->fill = (unsigned char)raw.data[at++];
        char align = raw.data[at++];
        out->align = align == '<' ? GROVE_FORMAT_ALIGN_LEFT :
                     align == '^' ? GROVE_FORMAT_ALIGN_CENTER : GROVE_FORMAT_ALIGN_RIGHT;
    } else if (at < raw.len &&
               (raw.data[at] == '<' || raw.data[at] == '>' || raw.data[at] == '^')) {
        char align = raw.data[at++];
        out->align = align == '<' ? GROVE_FORMAT_ALIGN_LEFT :
                     align == '^' ? GROVE_FORMAT_ALIGN_CENTER : GROVE_FORMAT_ALIGN_RIGHT;
    } else if (at < raw.len && raw.data[at] == '0') {
        /* `0` is the familiar right-aligned zero fill shorthand. Width is
           parsed afterwards, so `{:08x}` has fill zero and width eight. */
        out->fill = '0';
        out->align = GROVE_FORMAT_ALIGN_RIGHT;
        at++;
    }

    size_t width_start = at;
    (void)format_parse_decimal(c, literal, raw, &at, &out->width, "width");
    if (c->had_error) return false;

    if (out->fill == '0' && at == width_start) {
        grove_diag(c, GROVE_DIAG_ERROR, "E265", literal->span,
                   "write a width after zero fill, for example `{:08x}`",
                   "zero fill requires a width in format specifier '%.*s'",
                   (int)raw.len, raw.data);
        return false;
    }

    if (at < raw.len && raw.data[at] == '.') {
        at++;
        out->has_precision = true;
        if (!format_parse_decimal(c, literal, raw, &at, &out->precision, "precision")) {
            grove_diag(c, GROVE_DIAG_ERROR, "E265", literal->span,
                       "write digits after '.', for example `{:.2f}`",
                       "missing precision in format specifier '%.*s'",
                       (int)raw.len, raw.data);
            return false;
        }
    }

    if (!format_parse_kind(c, literal, raw, &at, out)) return false;
    if (at != raw.len) return false;
    if (out->has_precision && out->kind != GROVE_FORMAT_FLOAT) {
        grove_diag(c, GROVE_DIAG_ERROR, "E265", literal->span,
                   "precision is only valid with float format `f`, for example `{:.2f}`",
                   "precision requires format type 'f' in '%.*s'", (int)raw.len, raw.data);
        return false;
    }
    if (out->kind == GROVE_FORMAT_FLOAT && !out->has_precision) out->precision = 6;
    if (out->kind == GROVE_FORMAT_FLOAT && out->precision > 18) {
        grove_diag(c, GROVE_DIAG_ERROR, "E265", literal->span,
                   "use float precision from 0 to 18",
                   "float precision %llu exceeds the supported F64 decimal precision",
                   out->precision);
        return false;
    }
    return true;
}

static bool macro_parse_format_string(GroveCompiler *c, GroveAst *literal,
                                      GroveVec *pieces, GroveVec *specs) {
    const char *text = literal->name.data;
    size_t len = literal->name.len, start = 0;
    for (size_t i = 0; i < len; ++i) {
        if (text[i] != '{' && text[i] != '}') continue;
        if (i + 1 < len && text[i + 1] == text[i]) {
            size_t plen = i - start + 1;
            GroveAst *piece = grove_ast(c, AST_STRING, literal->span);
            char *buf = grove_arena_alloc(&c->arena, plen + 1, 1);
            memcpy(buf, text + start, plen - 1);
            buf[plen - 1] = text[i];
            buf[plen] = 0;
            piece->name = (GroveStr){buf, plen};
            grove_vec_push(pieces, piece);
            start = i + 2;
            i++;
            continue;
        }
        if (text[i] == '}') {
            grove_diag(c, GROVE_DIAG_ERROR, "E265", literal->span,
                       "escape a literal closing brace as '}}'",
                       "unmatched '}' in format string");
            return false;
        }
        size_t close = i + 1;
        while (close < len && text[close] != '}') close++;
        if (close >= len) {
            grove_diag(c, GROVE_DIAG_ERROR, "E265", literal->span,
                       "close every formatting placeholder with '}'",
                       "unclosed '{' in format string");
            return false;
        }
        size_t plen = i - start;
        GroveAst *piece = grove_ast(c, AST_STRING, literal->span);
        char *buf = grove_arena_alloc(&c->arena, plen + 1, 1);
        memcpy(buf, text + start, plen);
        buf[plen] = 0;
        piece->name = (GroveStr){buf, plen};
        grove_vec_push(pieces, piece);

        GroveParsedFormatSpec *spec = grove_arena_alloc(&c->arena, sizeof(*spec), _Alignof(GroveParsedFormatSpec));
        GroveStr raw = {text + i + 1, close - i - 1};
        if (!macro_parse_one_format_spec(c, literal, raw, spec)) return false;
        grove_vec_push(specs, spec);
        start = close + 1;
        i = close;
    }
    GroveAst *tail = grove_ast(c, AST_STRING, literal->span);
    size_t tlen = len - start;
    char *tbuf = grove_arena_alloc(&c->arena, tlen + 1, 1);
    memcpy(tbuf, text + start, tlen);
    tbuf[tlen] = 0;
    tail->name = (GroveStr){tbuf, tlen};
    grove_vec_push(pieces, tail);
    return true;
}

static GroveAst *format_make_spec_value(GroveCompiler *c, GroveSpan span,
                                        const GroveParsedFormatSpec *spec) {
    GroveAst *value = grove_ast(c, AST_STRUCT_LITERAL, span);
    value->type = macro_named_type(c, "FormatSpec", span);
    grove_vec_push(&value->children, format_make_field(c, span, "width",
        format_new_int(c, span, spec->width)));
    grove_vec_push(&value->children, format_make_field(c, span, "fill",
        format_new_int(c, span, spec->fill)));
    grove_vec_push(&value->children, format_make_field(c, span, "align",
        format_new_int(c, span, (unsigned long long)spec->align)));
    return value;
}

static const char *format_method_for_kind(GroveFormatKind kind) {
    switch (kind) {
        case GROVE_FORMAT_DEBUG: return "fmt_debug";
        case GROVE_FORMAT_LOWER_HEX: return "fmt_lower_hex";
        case GROVE_FORMAT_UPPER_HEX: return "fmt_upper_hex";
        case GROVE_FORMAT_BINARY: return "fmt_binary";
        case GROVE_FORMAT_OCTAL: return "fmt_octal";
        case GROVE_FORMAT_POINTER: return "fmt_pointer";
        case GROVE_FORMAT_FLOAT: return "fmt_float";
        case GROVE_FORMAT_DISPLAY: default: return "fmt";
    }
}

static GroveAst *format_make_renderer(GroveCompiler *c, GroveAst *capture,
                                      const GroveParsedFormatSpec *spec,
                                      GroveSpan span, unsigned serial,
                                      unsigned index) {
    GroveAst *render = grove_ast(c, AST_UNIT_FN, span);
    render->a = grove_ast(c, AST_BLOCK, span);
    render->type = grove_type(c, TYPE_UNIT, span);
    GroveStr sink_name = macro_unique_name(c, "__grove_fmt_field_sink", serial, index);
    GroveAst *sink = grove_ast(c, AST_PARAM, span);
    sink->name = sink_name;
    /* A padded field renderer receives the output sink that it should write
       into. Its parameter therefore has the ordinary sink function type. */
    sink->type = macro_sink_type(c, span);
    grove_vec_push(&render->children, sink);

    GroveVec args = {0};
    if (spec->kind == GROVE_FORMAT_FLOAT)
        grove_vec_push(&args, format_new_int(c, span, spec->precision));
    grove_vec_push(&args, format_new_name(c, span, sink_name));
    GroveAst *call = format_make_method_call(c,
        format_new_name(c, capture->span, capture->name),
        format_method_for_kind(spec->kind), args, span);
    /* Preserve the exact placeholder spelling for trait-mismatch diagnostics.
       Method lookup remains the normal trait mechanism. */
    call->extra = spec->source;
    grove_vec_push(&render->a->children, format_new_expr_stmt(c, call));
    return render;
}

/* `format_args` evaluates each placeholder expression once in the caller
 * frame, then its renderer invokes an ordinary library helper. That helper
 * collects the trait output into a growing buffer and performs width/fill/
 * alignment. No formatter behavior is hardcoded per user type. */
GroveAst *grove_lower_expand_format_args_intrinsic(GroveCompiler *c, GroveAst *call, GroveVec *prelude) {
    (void)prelude;
    if (call->children.len == 0 || ((GroveAst *)call->children.items[0])->kind != AST_STRING) {
        grove_diag(c, GROVE_DIAG_ERROR, "E265", call->span,
                   "the first format argument must be a string literal",
                   "format string must be a string literal");
        return call;
    }
    GroveAst *format = call->children.items[0];
    GroveVec pieces = {0}, specs = {0};
    if (!macro_parse_format_string(c, format, &pieces, &specs)) return call;
    if (specs.len + 1 != call->children.len) {
        grove_diag(c, GROVE_DIAG_ERROR, "E265", call->span,
                   "supply exactly one expression for each format placeholder",
                   "format string expects %zu arguments, but %zu argument%s supplied",
                   specs.len, call->children.len - 1,
                   call->children.len - 1 == 1 ? " was" : "s were");
        return call;
    }

    unsigned serial = grove_format_args_expansion_serial++;
    GroveVec captures = {0};
    GroveAst *args_value = grove_ast(c, AST_STRUCT_LITERAL, call->span);
    args_value->type = macro_named_type(c, "FormatArgs", call->span);
    args_value->ephemeral_format_args = true;

    GroveAst *render_field = grove_ast(c, AST_FIELD, call->span);
    render_field->name = grove_str("render");
    GroveAst *render = grove_ast(c, AST_UNIT_FN, call->span);
    render->a = grove_ast(c, AST_BLOCK, call->span);
    GroveStr sink_name = macro_unique_name(c, "__grove_fmt_sink", serial, 0);

    /* Capture source expressions in placeholder order. */
    for (size_t i = 0; i < specs.len; ++i) {
        GroveAst *capture = grove_ast(c, AST_PARAM,
            ((GroveAst *)call->children.items[i + 1])->span);
        capture->name = macro_unique_name(c, "__grove_fmt_arg", serial, (unsigned)i);
        capture->is_capture = true;
        /* This binding belongs to macro lowering, not to the user's source
           program. Keep it out of user-facing unused diagnostics without
           relying on its generated spelling. */
        capture->is_generated = true;
        capture->a = call->children.items[i + 1];
        grove_vec_push(&render->children, capture);
        grove_vec_push(&captures, capture);
        render->int_value++;
    }

    GroveAst *sink_param = grove_ast(c, AST_PARAM, call->span);
    sink_param->name = sink_name;
    sink_param->type = macro_sink_type(c, call->span);
    sink_param->is_generated = true;
    grove_vec_push(&render->children, sink_param);
    render->type = grove_type(c, TYPE_UNIT, call->span);

    for (size_t i = 0; i < pieces.len; ++i) {
        GroveAst *piece = pieces.items[i];
        if (piece && piece->name.len) {
            GroveVec args = {0};
            grove_vec_push(&args, piece);
            grove_vec_push(&render->a->children,
                format_new_expr_stmt(c, format_make_call(c,
                    format_new_name(c, call->span, sink_name), args, call->span)));
        }
        if (i < specs.len) {
            GroveParsedFormatSpec *spec = specs.items[i];
            GroveVec args = {0};
            grove_vec_push(&args, format_new_name(c, call->span, sink_name));
            grove_vec_push(&args, format_make_spec_value(c, call->span, spec));
            grove_vec_push(&args, format_make_renderer(c, captures.items[i], spec,
                                                        call->span, serial, (unsigned)i));
            GroveAst *padded = format_make_namespace_call(c, "fmt", "write_padded", args, call->span);
            /* Preserve source spelling for trait-missing diagnostics. */
            padded->extra = (GroveStr){0};
            grove_vec_push(&render->a->children, format_new_expr_stmt(c, padded));
        }
    }

    render_field->a = render;
    grove_vec_push(&args_value->children, render_field);
    return args_value;
}
