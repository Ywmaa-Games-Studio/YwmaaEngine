#pragma once
// YScript syntax highlighting tokens and forgiving AST/IR code intelligence:
// diagnostics, symbols, autocomplete, hover docs, signature help, and external API
// catalog (YPROPERTY_DESC components from YWORLD and `.ywmaa/yscript_api.json`).
//
// Pure-C engine header (zero UI dependencies). Implemented in script_yscript/src/yscript_analysis.c
// with no-op stubs in engine/src/scripting/script_yscript.c when -Dscript-yscript=false.

#include "defines.h"
#include "memory/allocator.h"

struct YWORLD;

// ---- Syntax Highlighting ----

typedef enum E_YSCRIPT_HIGHLIGHT_KIND {
    YSCRIPT_HL_PLAIN = 0,
    YSCRIPT_HL_COMMENT,
    YSCRIPT_HL_KEYWORD,
    YSCRIPT_HL_TYPE,
    YSCRIPT_HL_BUILTIN,
    YSCRIPT_HL_FUNCTION,
    YSCRIPT_HL_NUMBER,
    YSCRIPT_HL_STRING,
    YSCRIPT_HL_ATTRIBUTE,
    YSCRIPT_HL_OPERATOR,
    YSCRIPT_HL_ERROR,
} E_YSCRIPT_HIGHLIGHT_KIND;

typedef struct YSCRIPT_HIGHLIGHT_SPAN {
    u32 offset;
    u32 length;
    u32 line;
    u32 column;
    E_YSCRIPT_HIGHLIGHT_KIND kind;
} YSCRIPT_HIGHLIGHT_SPAN;

#if defined(YSCRIPT_YSCRIPT_ENABLED) && YSCRIPT_YSCRIPT_ENABLED
/** @brief Lexes `source` using yscript_lexer and classifies highlight spans. Returns total span count. */
YAPI u32 yscript_analysis_tokenize(const char* source, u64 length, YSCRIPT_HIGHLIGHT_SPAN* out_spans, u32 max_spans);
#endif

// ---- External API Catalog (YWORLD YPROPERTY_DESC + .ywmaa/yscript_api.json) ----

typedef struct YSCRIPT_API_PROP {
    char name[64];
    char type_name[32];
    char doc[160];
    b8 is_readonly;
} YSCRIPT_API_PROP;

typedef struct YSCRIPT_API_COMPONENT {
    char name[64];
    char doc[160];
    YSCRIPT_API_PROP* props;
    u32 prop_count;
    u32 prop_cap;
} YSCRIPT_API_COMPONENT;

typedef struct YSCRIPT_API_FUNC {
    char name[64];
    char signature[160];
    char return_type[32];
    char doc[256];
    char param_names[6][32];
    char param_types[6][32];
    u32 param_count;
} YSCRIPT_API_FUNC;

typedef struct YSCRIPT_API_CATALOG {
    ALLOCATOR alloc;
    YSCRIPT_API_COMPONENT* components;
    u32 component_count;
    u32 component_cap;
    YSCRIPT_API_FUNC* funcs;
    u32 func_count;
    u32 func_cap;
} YSCRIPT_API_CATALOG;

#if defined(YSCRIPT_YSCRIPT_ENABLED) && YSCRIPT_YSCRIPT_ENABLED
YAPI void yscript_api_catalog_init(YSCRIPT_API_CATALOG* cat, const ALLOCATOR* alloc);
YAPI void yscript_api_catalog_clear(YSCRIPT_API_CATALOG* cat);
YAPI void yscript_api_catalog_destroy(YSCRIPT_API_CATALOG* cat);
/** @brief Populates components & YPROPERTY_DESC fields registered in `world`. Returns number of components loaded. */
YAPI u32 yscript_api_catalog_load_world(YSCRIPT_API_CATALOG* cat, const struct YWORLD* world);
/** @brief Parses `.ywmaa/yscript_api.json` contents into `cat`. Merges/deduplicates by name. */
YAPI b8 yscript_api_catalog_load_json(YSCRIPT_API_CATALOG* cat, const char* json, u64 length);
/** @brief Reads and parses a JSON API catalog file from disk/VFS into `cat`. */
YAPI b8 yscript_api_catalog_load_file(YSCRIPT_API_CATALOG* cat, const char* path);
#endif

// ---- Diagnostics, Symbols & Code Intelligence ----

typedef struct YSCRIPT_ANALYSIS_DIAG {
    u32 line;
    u32 column;
    u32 offset;
    u32 length;
    b8 is_warning;
    char message[160];
} YSCRIPT_ANALYSIS_DIAG;

typedef enum E_YSCRIPT_SYMBOL_KIND {
    YSCRIPT_SYM_GLOBAL_VAR = 0,
    YSCRIPT_SYM_GLOBAL_CONST,
    YSCRIPT_SYM_FUNC,
    YSCRIPT_SYM_PARAM,
    YSCRIPT_SYM_LOCAL_VAR,
    YSCRIPT_SYM_LOCAL_CONST,
    YSCRIPT_SYM_BUILTIN,
    YSCRIPT_SYM_TYPE,
    YSCRIPT_SYM_NAMESPACE,
    YSCRIPT_SYM_COMPONENT,
    YSCRIPT_SYM_PROPERTY,
    YSCRIPT_SYM_ATTRIBUTE,
    YSCRIPT_SYM_KEYWORD,
} E_YSCRIPT_SYMBOL_KIND;

typedef struct YSCRIPT_SYMBOL {
    char name[64];
    char detail[128];
    char doc[256];
    char type_name[32];
    char return_type[32];
    char param_names[6][32];
    char param_types[6][32];
    u32 param_count;
    E_YSCRIPT_SYMBOL_KIND kind;
    u32 scope_start;
    u32 scope_end;
    u32 decl_line;
    u32 decl_offset;
} YSCRIPT_SYMBOL;

typedef struct YSCRIPT_COMPLETION {
    char label[64];
    char insert_text[96];
    char detail[128];
    char doc[256];
    E_YSCRIPT_SYMBOL_KIND kind;
    i32 score;
} YSCRIPT_COMPLETION;

typedef struct YSCRIPT_HOVER_INFO {
    char title[160];
    char doc[256];
    E_YSCRIPT_SYMBOL_KIND kind;
    u32 offset;
    u32 length;
    u32 line;
} YSCRIPT_HOVER_INFO;

typedef struct YSCRIPT_SIGNATURE_HELP {
    char callee[64];
    char signature[192];
    char doc[256];
    char param_labels[6][64];
    u32 param_count;
    u32 active_param;
} YSCRIPT_SIGNATURE_HELP;

typedef struct YSCRIPT_DOC_ANALYSIS YSCRIPT_DOC_ANALYSIS;

#if defined(YSCRIPT_YSCRIPT_ENABLED) && YSCRIPT_YSCRIPT_ENABLED

YAPI YSCRIPT_DOC_ANALYSIS* yscript_analysis_create(const char* source, u64 length, const ALLOCATOR* alloc);
YAPI void yscript_analysis_destroy(YSCRIPT_DOC_ANALYSIS* doc);
YAPI u32 yscript_analysis_diagnostics(const YSCRIPT_DOC_ANALYSIS* doc, const YSCRIPT_ANALYSIS_DIAG** out_diags);
YAPI u32 yscript_analysis_symbols(const YSCRIPT_DOC_ANALYSIS* doc, const YSCRIPT_SYMBOL** out_syms);
YAPI u32 yscript_analysis_complete(const YSCRIPT_DOC_ANALYSIS* doc, const YSCRIPT_API_CATALOG* api, u32 cursor_offset, YSCRIPT_COMPLETION* out_items, u32 max_items, u32* out_replace_start, u32* out_replace_end);
YAPI b8 yscript_analysis_hover(const YSCRIPT_DOC_ANALYSIS* doc, const YSCRIPT_API_CATALOG* api, u32 byte_offset, YSCRIPT_HOVER_INFO* out_hover);
YAPI b8 yscript_analysis_signature_help(const YSCRIPT_DOC_ANALYSIS* doc, const YSCRIPT_API_CATALOG* api, u32 cursor_offset, YSCRIPT_SIGNATURE_HELP* out_sig);

#else

static inline u32 yscript_analysis_tokenize(const char* source, u64 length, YSCRIPT_HIGHLIGHT_SPAN* out_spans, u32 max_spans) {
    (void)source; (void)length; (void)out_spans; (void)max_spans; return 0;
}
static inline void yscript_api_catalog_init(YSCRIPT_API_CATALOG* cat, const ALLOCATOR* alloc) {
    (void)alloc; if (cat) *cat = (YSCRIPT_API_CATALOG){0};
}
static inline void yscript_api_catalog_clear(YSCRIPT_API_CATALOG* cat) { (void)cat; }
static inline void yscript_api_catalog_destroy(YSCRIPT_API_CATALOG* cat) { (void)cat; }
static inline u32 yscript_api_catalog_load_world(YSCRIPT_API_CATALOG* cat, const struct YWORLD* world) {
    (void)cat; (void)world; return 0;
}
static inline b8 yscript_api_catalog_load_json(YSCRIPT_API_CATALOG* cat, const char* json, u64 length) {
    (void)cat; (void)json; (void)length; return false;
}
static inline b8 yscript_api_catalog_load_file(YSCRIPT_API_CATALOG* cat, const char* path) {
    (void)cat; (void)path; return false;
}
static inline YSCRIPT_DOC_ANALYSIS* yscript_analysis_create(const char* source, u64 length, const ALLOCATOR* alloc) {
    (void)source; (void)length; (void)alloc; return 0;
}
static inline void yscript_analysis_destroy(YSCRIPT_DOC_ANALYSIS* doc) { (void)doc; }
static inline u32 yscript_analysis_diagnostics(const YSCRIPT_DOC_ANALYSIS* doc, const YSCRIPT_ANALYSIS_DIAG** out_diags) {
    (void)doc; if (out_diags) *out_diags = 0; return 0;
}
static inline u32 yscript_analysis_symbols(const YSCRIPT_DOC_ANALYSIS* doc, const YSCRIPT_SYMBOL** out_syms) {
    (void)doc; if (out_syms) *out_syms = 0; return 0;
}
static inline u32 yscript_analysis_complete(const YSCRIPT_DOC_ANALYSIS* doc, const YSCRIPT_API_CATALOG* api, u32 cursor_offset, YSCRIPT_COMPLETION* out_items, u32 max_items, u32* out_replace_start, u32* out_replace_end) {
    (void)doc; (void)api; (void)cursor_offset; (void)out_items; (void)max_items;
    if (out_replace_start) *out_replace_start = cursor_offset;
    if (out_replace_end) *out_replace_end = cursor_offset;
    return 0;
}
static inline b8 yscript_analysis_hover(const YSCRIPT_DOC_ANALYSIS* doc, const YSCRIPT_API_CATALOG* api, u32 byte_offset, YSCRIPT_HOVER_INFO* out_hover) {
    (void)doc; (void)api; (void)byte_offset; (void)out_hover; return false;
}
static inline b8 yscript_analysis_signature_help(const YSCRIPT_DOC_ANALYSIS* doc, const YSCRIPT_API_CATALOG* api, u32 cursor_offset, YSCRIPT_SIGNATURE_HELP* out_sig) {
    (void)doc; (void)api; (void)cursor_offset; (void)out_sig; return false;
}

#endif
