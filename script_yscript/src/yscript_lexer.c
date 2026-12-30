#include "yscript_lexer.h"

#include <string.h>

static b8 is_alpha(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static b8 is_digit(char c) {
    return c >= '0' && c <= '9';
}

static b8 is_alnum(char c) {
    return is_alpha(c) || is_digit(c);
}

static char peek_at(const YSCRIPT_LEXER* lex, u32 offset) {
    u64 idx = (u64)lex->pos + (u64)offset;
    return (idx < lex->length) ? lex->source[idx] : '\0';
}

static char advance_char(YSCRIPT_LEXER* lex) {
    if ((u64)lex->pos >= lex->length) return '\0';
    char c = lex->source[lex->pos++];
    if (c == '\n') {
        ++lex->line;
        lex->column = 1U;
    } else {
        ++lex->column;
    }
    return c;
}

static E_YSCRIPT_TOK keyword_kind(const char* text, u32 len) {
    switch (len) {
        case 2:
            if (memcmp(text, "if", 2) == 0) return YTOK_IF;
            break;
        case 3:
            if (memcmp(text, "var", 3) == 0) return YTOK_VAR;
            if (memcmp(text, "for", 3) == 0) return YTOK_FOR;
            break;
        case 4:
            if (memcmp(text, "func", 4) == 0) return YTOK_FUNC;
            if (memcmp(text, "else", 4) == 0) return YTOK_ELSE;
            if (memcmp(text, "true", 4) == 0) return YTOK_TRUE;
            break;
        case 5:
            if (memcmp(text, "const", 5) == 0) return YTOK_CONST;
            if (memcmp(text, "while", 5) == 0) return YTOK_WHILE;
            if (memcmp(text, "break", 5) == 0) return YTOK_BREAK;
            if (memcmp(text, "false", 5) == 0) return YTOK_FALSE;
            break;
        case 6:
            if (memcmp(text, "return", 6) == 0) return YTOK_RETURN;
            break;
        case 8:
            if (memcmp(text, "continue", 8) == 0) return YTOK_CONTINUE;
            break;
        default:
            break;
    }
    return YTOK_IDENT;
}

void yscript_lexer_init(YSCRIPT_LEXER* lex, const char* source, u64 length) {
    lex->source = source ? source : "";
    lex->length = length;
    lex->pos = 0;
    lex->line = 1U;
    lex->column = 1U;
}

YSCRIPT_TOKEN yscript_lexer_next(YSCRIPT_LEXER* lex) {
    // Skip horizontal whitespace only; newlines and comments are emitted explicitly as trivia tokens.
    while ((u64)lex->pos < lex->length) {
        char c = peek_at(lex, 0);
        if (c == ' ' || c == '\t' || c == '\r') {
            (void)advance_char(lex);
        } else {
            break;
        }
    }

    YSCRIPT_SPAN sp = {
        .offset = lex->pos,
        .length = 0,
        .line = lex->line,
        .column = lex->column,
    };

    if ((u64)lex->pos >= lex->length) {
        return (YSCRIPT_TOKEN){.kind = YTOK_EOF, .span = sp};
    }

    char c = advance_char(lex);

    if (c == '\n') {
        sp.length = 1U;
        return (YSCRIPT_TOKEN){.kind = YTOK_NEWLINE, .span = sp};
    }

    if (c == '#') {
        while ((u64)lex->pos < lex->length && peek_at(lex, 0) != '\n' && peek_at(lex, 0) != '\r') {
            (void)advance_char(lex);
        }
        sp.length = lex->pos - sp.offset;
        return (YSCRIPT_TOKEN){.kind = YTOK_COMMENT, .span = sp};
    }

    if (is_alpha(c)) {
        while ((u64)lex->pos < lex->length && is_alnum(peek_at(lex, 0))) {
            (void)advance_char(lex);
        }
        sp.length = lex->pos - sp.offset;
        return (YSCRIPT_TOKEN){.kind = keyword_kind(lex->source + sp.offset, sp.length), .span = sp};
    }

    if (is_digit(c)) {
        b8 is_float = false;
        while ((u64)lex->pos < lex->length && is_digit(peek_at(lex, 0))) {
            (void)advance_char(lex);
        }
        if ((u64)lex->pos + 1U < lex->length && peek_at(lex, 0) == '.' && is_digit(peek_at(lex, 1))) {
            is_float = true;
            (void)advance_char(lex);
            while ((u64)lex->pos < lex->length && is_digit(peek_at(lex, 0))) {
                (void)advance_char(lex);
            }
        }
        if ((u64)lex->pos < lex->length && (peek_at(lex, 0) == 'e' || peek_at(lex, 0) == 'E')) {
            char next = peek_at(lex, 1);
            if (is_digit(next) || ((next == '+' || next == '-') && is_digit(peek_at(lex, 2)))) {
                is_float = true;
                (void)advance_char(lex);
                if (peek_at(lex, 0) == '+' || peek_at(lex, 0) == '-') (void)advance_char(lex);
                while ((u64)lex->pos < lex->length && is_digit(peek_at(lex, 0))) {
                    (void)advance_char(lex);
                }
            }
        }
        sp.length = lex->pos - sp.offset;
        return (YSCRIPT_TOKEN){.kind = is_float ? YTOK_FLOAT : YTOK_INT, .span = sp};
    }

    if (c == '"') {
        while ((u64)lex->pos < lex->length) {
            char sc = peek_at(lex, 0);
            if (sc == '\n') break;
            (void)advance_char(lex);
            if (sc == '\\' && (u64)lex->pos < lex->length && peek_at(lex, 0) != '\n') {
                (void)advance_char(lex);
            } else if (sc == '"') {
                sp.length = lex->pos - sp.offset;
                return (YSCRIPT_TOKEN){.kind = YTOK_STRING, .span = sp};
            }
        }
        sp.length = lex->pos - sp.offset;
        return (YSCRIPT_TOKEN){.kind = YTOK_ERROR, .span = sp};
    }

    E_YSCRIPT_TOK kind = YTOK_ERROR;
    char next = peek_at(lex, 0);
    switch (c) {
        case '+':
            if (next == '=') { (void)advance_char(lex); kind = YTOK_PLUS_ASSIGN; }
            else kind = YTOK_PLUS;
            break;
        case '-':
            if (next == '>') { (void)advance_char(lex); kind = YTOK_ARROW; }
            else if (next == '=') { (void)advance_char(lex); kind = YTOK_MINUS_ASSIGN; }
            else kind = YTOK_MINUS;
            break;
        case '*':
            if (next == '=') { (void)advance_char(lex); kind = YTOK_STAR_ASSIGN; }
            else kind = YTOK_STAR;
            break;
        case '/':
            if (next == '=') { (void)advance_char(lex); kind = YTOK_SLASH_ASSIGN; }
            else kind = YTOK_SLASH;
            break;
        case '%': kind = YTOK_PERCENT; break;
        case '=':
            if (next == '=') { (void)advance_char(lex); kind = YTOK_EQ; }
            else kind = YTOK_ASSIGN;
            break;
        case '!':
            if (next == '=') { (void)advance_char(lex); kind = YTOK_NE; }
            else kind = YTOK_BANG;
            break;
        case '<':
            if (next == '=') { (void)advance_char(lex); kind = YTOK_LE; }
            else kind = YTOK_LT;
            break;
        case '>':
            if (next == '=') { (void)advance_char(lex); kind = YTOK_GE; }
            else kind = YTOK_GT;
            break;
        case '&':
            if (next == '&') { (void)advance_char(lex); kind = YTOK_AND; }
            break;
        case '|':
            if (next == '|') { (void)advance_char(lex); kind = YTOK_OR; }
            break;
        case '@': kind = YTOK_AT; break;
        case ':': kind = YTOK_COLON; break;
        case ';': kind = YTOK_SEMI; break;
        case ',': kind = YTOK_COMMA; break;
        case '.': kind = YTOK_DOT; break;
        case '(': kind = YTOK_LPAREN; break;
        case ')': kind = YTOK_RPAREN; break;
        case '{': kind = YTOK_LBRACE; break;
        case '}': kind = YTOK_RBRACE; break;
        case '[': kind = YTOK_LBRACKET; break;
        case ']': kind = YTOK_RBRACKET; break;
        default: kind = YTOK_ERROR; break;
    }

    sp.length = lex->pos - sp.offset;
    return (YSCRIPT_TOKEN){.kind = kind, .span = sp};
}
