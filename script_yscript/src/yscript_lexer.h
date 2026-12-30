#pragma once

#include "yscript_ast.h"

typedef enum E_YSCRIPT_TOK {
    YTOK_EOF = 0,
    YTOK_ERROR,
    YTOK_NEWLINE,
    YTOK_COMMENT,
    YTOK_IDENT,
    YTOK_INT,
    YTOK_FLOAT,
    YTOK_STRING,
    // Keywords
    YTOK_VAR,
    YTOK_CONST,
    YTOK_FUNC,
    YTOK_IF,
    YTOK_ELSE,
    YTOK_WHILE,
    YTOK_FOR,
    YTOK_RETURN,
    YTOK_BREAK,
    YTOK_CONTINUE,
    YTOK_TRUE,
    YTOK_FALSE,
    // Operators & punctuation
    YTOK_PLUS,
    YTOK_MINUS,
    YTOK_STAR,
    YTOK_SLASH,
    YTOK_PERCENT,
    YTOK_ASSIGN,
    YTOK_PLUS_ASSIGN,
    YTOK_MINUS_ASSIGN,
    YTOK_STAR_ASSIGN,
    YTOK_SLASH_ASSIGN,
    YTOK_EQ,
    YTOK_NE,
    YTOK_LT,
    YTOK_LE,
    YTOK_GT,
    YTOK_GE,
    YTOK_AND,
    YTOK_OR,
    YTOK_BANG,
    YTOK_ARROW,
    YTOK_AT,
    YTOK_COLON,
    YTOK_SEMI,
    YTOK_COMMA,
    YTOK_DOT,
    YTOK_LPAREN,
    YTOK_RPAREN,
    YTOK_LBRACE,
    YTOK_RBRACE,
    YTOK_LBRACKET,
    YTOK_RBRACKET,
} E_YSCRIPT_TOK;

typedef struct YSCRIPT_TOKEN {
    E_YSCRIPT_TOK kind;
    YSCRIPT_SPAN span;
} YSCRIPT_TOKEN;

typedef struct YSCRIPT_LEXER {
    const char* source;
    u64 length;
    u32 pos;
    u32 line;
    u32 column;
} YSCRIPT_LEXER;

void yscript_lexer_init(YSCRIPT_LEXER* lex, const char* source, u64 length);
YSCRIPT_TOKEN yscript_lexer_next(YSCRIPT_LEXER* lex);
