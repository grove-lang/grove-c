#ifndef GROVE_PARSE_PARSER_H
#define GROVE_PARSE_PARSER_H

#include <grove/ast/ast.h>
#include <grove/lex/token.h>
#include <grove/source/file.h>
#include <grove/support/vec.h>

typedef struct GroveCompiler GroveCompiler;

GroveAst *grove_parse_module(GroveCompiler *compiler, GroveSource *source, GroveVec *tokens);

#endif
