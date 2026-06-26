#ifndef GROVE_LEX_LEXER_H
#define GROVE_LEX_LEXER_H

#include <grove/lex/token.h>
#include <grove/source/file.h>
#include <grove/support/vec.h>

typedef struct GroveCompiler GroveCompiler;

void grove_lex(GroveCompiler *compiler, GroveSource *source, GroveVec *out_tokens);

#endif
