#include "scripting/yscript_analysis.h"

#include "yscript_ast.h"
#include "yscript_lexer.h"

#include "core/yreflect.h"
#include "io/filesystem.h"
#include "scene/yworld.h"
#include "scripting/yscript_ir.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---- Built-in metadata tables ----

typedef struct BUILTIN_META {
    const char* name;
    const char* return_type;
    const char* doc;
    u8 param_count;
    const char* params[6];
} BUILTIN_META;

static const BUILTIN_META g_builtins[] = {
    // Lifecycle hooks
    {"on_create", "void", "Called once when the script instance is first created on an entity.", 0, {0}},
    {"on_fixed_update", "void", "Called once per deterministic physics tick.", 1, {"dt: float"}},
    {"on_update", "void", "Called once per rendered frame.", 1, {"dt: float"}},
    {"on_event", "void", "Called when an engine or script event is delivered to this entity.", 3, {"name: Name", "sender: Entity", "payload: int64"}},
    {"on_destroy", "void", "Called when the entity or script instance is destroyed.", 0, {0}},
    // Logging
    {"print", "void", "Prints a value to the engine console.", 1, {"value: any"}},
    {"print_info", "void", "Logs an informational message.", 1, {"msg: string"}},
    {"print_warning", "void", "Logs a warning message.", 1, {"msg: string"}},
    {"print_error", "void", "Logs an error message.", 1, {"msg: string"}},
    {"print_debug", "void", "Logs a debug message.", 1, {"msg: string"}},
    {"print_trace", "void", "Logs a trace message.", 1, {"msg: string"}},
    {"log", "bool", "Writes a message through the capability-checked host logger.", 2, {"level: int", "msg: string"}},
    {"last_error", "int", "Returns the status code of the most recent host call error.", 0, {0}},
    // Entity namespace
    {"Entity.is_alive", "bool", "Returns true if the entity handle refers to a live entity.", 1, {"entity: Entity"}},
    {"Entity.spawn", "Entity", "Spawns a new entity in the current world.", 0, {0}},
    {"Entity.despawn", "bool", "Despawns the given entity from the current world.", 1, {"entity: Entity"}},
    {"Entity.find", "Entity", "Finds a live entity by its name.", 1, {"name: string"}},
    {"Entity.set_parent", "bool", "Reparents an entity beneath another parent entity.", 2, {"child: Entity", "parent: Entity"}},
    // Transforms (entity-scoped)
    {"get_position", "Vector3", "Gets the local position of this entity (or target entity).", 0, {0}},
    {"set_position", "bool", "Sets the local position and marks the entity transform dirty.", 1, {"pos: Vector3"}},
    {"translate", "bool", "Translates this entity by delta and marks its transform dirty.", 1, {"delta: Vector3"}},
    {"get_rotation", "Quat", "Gets the local rotation quaternion of this entity.", 0, {0}},
    {"set_rotation", "bool", "Sets the local rotation quaternion and marks it dirty.", 1, {"rot: Quat"}},
    {"rotate_axis_angle", "bool", "Rotates this entity around axis by angle radians.", 2, {"axis: Vector3", "angle: float"}},
    {"get_scale", "Vector3", "Gets the local scale of this entity.", 0, {0}},
    {"set_scale", "bool", "Sets the local scale and marks the entity transform dirty.", 1, {"scale: Vector3"}},
    // Reflected component properties
    {"has_component", "bool", "Returns true if this entity has the named reflected component.", 1, {"component: string"}},
    {"get_property_float", "float", "Reads a float property from a reflected component.", 2, {"component: string", "property: string"}},
    {"set_property_float", "bool", "Writes a float property on a reflected component.", 3, {"component: string", "property: string", "value: float"}},
    {"get_property_int", "int", "Reads an int property from a reflected component.", 2, {"component: string", "property: string"}},
    {"set_property_int", "bool", "Writes an int property on a reflected component.", 3, {"component: string", "property: string", "value: int"}},
    {"get_property_bool", "bool", "Reads a bool property from a reflected component.", 2, {"component: string", "property: string"}},
    {"set_property_bool", "bool", "Writes a bool property on a reflected component.", 3, {"component: string", "property: string", "value: bool"}},
    {"get_property_vec3", "Vector3", "Reads a Vector3 property from a reflected component.", 2, {"component: string", "property: string"}},
    {"set_property_vec3", "bool", "Writes a Vector3 property on a reflected component.", 3, {"component: string", "property: string", "value: Vector3"}},
    // Input namespace
    {"Input.action_down", "bool", "Returns true while the named input action is held.", 1, {"action: string"}},
    {"Input.action_just_pressed", "bool", "Returns true on the frame the named action was pressed.", 1, {"action: string"}},
    {"Input.action_just_released", "bool", "Returns true on the frame the named action was released.", 1, {"action: string"}},
    {"Input.action_value", "float", "Returns the analog axis value of the named action.", 1, {"action: string"}},
    {"Input.action_vector2", "Vector2", "Returns the 2D composite vector of the named action.", 1, {"action: string"}},
    // Physics namespace
    {"Physics.add_force", "bool", "Applies a continuous force vector to the physics body.", 1, {"force: Vector3"}},
    {"Physics.add_impulse", "bool", "Applies an instantaneous impulse vector to the physics body.", 1, {"impulse: Vector3"}},
    {"Physics.add_torque", "bool", "Applies a torque vector to the physics body.", 1, {"torque: Vector3"}},
    {"Physics.set_velocity", "bool", "Sets linear and angular velocity on the physics body.", 2, {"linear: Vector3", "angular: Vector3"}},
    // Audio namespace
    {"Audio.play", "bool", "Plays the audio source on this entity (or target entity).", 0, {0}},
    {"Audio.stop", "bool", "Stops the audio source on this entity.", 0, {0}},
    {"Audio.pause", "bool", "Pauses or resumes the audio source.", 1, {"paused: bool"}},
    {"Audio.is_playing", "bool", "Returns true if the audio source is currently playing.", 0, {0}},
    // Events namespace
    {"Events.emit", "bool", "Emits a named event onto the world's bounded event queue.", 2, {"name: Name", "payload: int64"}},
    // Math & utilities
    {"sin", "float", "Returns the sine of x (in radians).", 1, {"x: float"}},
    {"cos", "float", "Returns the cosine of x (in radians).", 1, {"x: float"}},
    {"tan", "float", "Returns the tangent of x (in radians).", 1, {"x: float"}},
    {"sqrt", "float", "Returns the square root of x.", 1, {"x: float"}},
    {"abs", "float", "Returns the absolute value of x.", 1, {"x: float"}},
    {"floor", "float", "Rounds x down to the nearest integer.", 1, {"x: float"}},
    {"ceil", "float", "Rounds x up to the nearest integer.", 1, {"x: float"}},
    {"min", "float", "Returns the smaller of a and b.", 2, {"a: float", "b: float"}},
    {"max", "float", "Returns the larger of a and b.", 2, {"a: float", "b: float"}},
    {"clamp", "float", "Clamps x into [lo, hi].", 3, {"x: float", "lo: float", "hi: float"}},
    {"lerp", "float", "Linearly interpolates between a and b by t.", 3, {"a: float", "b: float", "t: float"}},
    {"deg_to_rad", "float", "Converts degrees to radians.", 1, {"deg: float"}},
    {"rad_to_deg", "float", "Converts radians to degrees.", 1, {"rad: float"}},
    {"vec3_length", "float", "Returns the Euclidean length of a Vector3.", 1, {"v: Vector3"}},
    {"vec3_normalize", "Vector3", "Returns a unit-length copy of a Vector3.", 1, {"v: Vector3"}},
    {"vec3_dot", "float", "Returns the dot product of two Vector3 values.", 2, {"a: Vector3", "b: Vector3"}},
    {"vec3_cross", "Vector3", "Returns the cross product of two Vector3 values.", 2, {"a: Vector3", "b: Vector3"}},
    {"Name", "Name", "Hashes a string into an interned engine yname handle.", 1, {"text: string"}},
    {"len", "int", "Returns the length of an Array or string.", 1, {"value: any"}},
    {"push", "void", "Appends an element to an Array.", 2, {"array: Array", "value: any"}},
    // Constructors
    {"Vector2", "Vector2", "Constructs a 2D vector (x, y).", 2, {"x: float", "y: float"}},
    {"Vector3", "Vector3", "Constructs a 3D vector (x, y, z).", 3, {"x: float", "y: float", "z: float"}},
    {"Vector4", "Vector4", "Constructs a 4D vector (x, y, z, w).", 4, {"x: float", "y: float", "z: float", "w: float"}},
    {"Quat", "Quat", "Constructs a quaternion (x, y, z, w).", 4, {"x: float", "y: float", "z: float", "w: float"}},
    {"Color", "Color", "Constructs an RGBA color (r, g, b, a).", 4, {"r: float", "g: float", "b: float", "a: float"}},
};
static const u32 g_builtin_count = (u32)(sizeof(g_builtins) / sizeof(g_builtins[0]));

static const char* const g_types[] = {
    "void", "bool", "int", "int64", "i32", "i64", "float", "float64", "f32", "f64",
    "Vector2", "Vec2", "Vector3", "Vec3", "Vector4", "Vec4", "Quat", "Quaternion", "Color",
    "string", "Entity", "Name", "yname", "Array"
};
static const u32 g_type_count = (u32)(sizeof(g_types) / sizeof(g_types[0]));

static const char* const g_namespaces[] = {"Entity", "Input", "Physics", "Audio", "Events"};
static const u32 g_namespace_count = (u32)(sizeof(g_namespaces) / sizeof(g_namespaces[0]));

static const char* const g_keywords[] = {
    "var", "const", "func", "if", "else", "while", "for", "return", "break", "continue", "true", "false", "self"
};
static const u32 g_keyword_count = (u32)(sizeof(g_keywords) / sizeof(g_keywords[0]));

typedef struct ATTR_META {
    const char* name;
    const char* detail;
    const char* doc;
} ATTR_META;

static const ATTR_META g_attrs[] = {
    {"range", "@range(min, max, step)", "Constrains a numeric Inspector property slider range and step."},
    {"label", "@label(\"Text\")", "Overrides the display name shown in the Editor Inspector."},
    {"tooltip", "@tooltip(\"Text\")", "Adds hover help text for the property in the Editor Inspector."},
    {"readonly", "@readonly", "Displays the property as read-only in the Editor Inspector."},
    {"hidden", "@hidden", "Hides this var from the Editor Inspector reflection schema."},
    {"old_name", "@old_name(\"prev\")", "Preserves values across hot-reload/scene migration when renaming a var."},
};
static const u32 g_attr_count = (u32)(sizeof(g_attrs) / sizeof(g_attrs[0]));

static b8 is_ident_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

static char to_lower_c(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static b8 str_eq_n(const char* a, u32 alen, const char* b) {
    u64 blen = strlen(b);
    return (u64)alen == blen && (alen == 0 || memcmp(a, b, alen) == 0);
}

static i32 match_score(const char* label, const char* prefix) {
    if (!prefix || !prefix[0]) return 10;
    u64 plen = strlen(prefix);
    u64 llen = strlen(label);
    if (plen > llen) return -1;
    // Exact prefix match (case-sensitive best, then case-insensitive).
    if (memcmp(label, prefix, plen) == 0) return 100;
    b8 ci_prefix = true;
    for (u64 i = 0; i < plen; ++i) {
        if (to_lower_c(label[i]) != to_lower_c(prefix[i])) { ci_prefix = false; break; }
    }
    if (ci_prefix) return 80;
    // Substring match (case-insensitive).
    for (u64 i = 0; i + plen <= llen; ++i) {
        b8 ok = true;
        for (u64 j = 0; j < plen; ++j) {
            if (to_lower_c(label[i + j]) != to_lower_c(prefix[j])) { ok = false; break; }
        }
        if (ok) return 40;
    }
    return -1;
}

static b8 is_type_name_str(const char* s, u32 len) {
    for (u32 i = 0; i < g_type_count; ++i) {
        if (str_eq_n(s, len, g_types[i])) return true;
    }
    return false;
}

static b8 is_namespace_str(const char* s, u32 len) {
    for (u32 i = 0; i < g_namespace_count; ++i) {
        if (str_eq_n(s, len, g_namespaces[i])) return true;
    }
    return false;
}

static b8 is_builtin_fn_str(const char* s, u32 len) {
    for (u32 i = 0; i < g_builtin_count; ++i) {
        if (str_eq_n(s, len, g_builtins[i].name)) return true;
    }
    return false;
}

static const BUILTIN_META* find_builtin(const char* name) {
    for (u32 i = 0; i < g_builtin_count; ++i) {
        if (strcmp(g_builtins[i].name, name) == 0) return &g_builtins[i];
    }
    return 0;
}

static void build_builtin_sig(const BUILTIN_META* b, char* out, u32 cap) {
    char args[128];
    args[0] = '\0';
    u32 pos = 0;
    for (u32 i = 0; i < b->param_count; ++i) {
        int n = snprintf(args + pos, sizeof(args) - pos, "%s%s", i > 0 ? ", " : "", b->params[i]);
        if (n > 0 && (u32)n < sizeof(args) - pos) pos += (u32)n;
    }
    if (strcmp(b->return_type, "void") == 0) snprintf(out, cap, "%s(%s)", b->name, args);
    else snprintf(out, cap, "%s(%s) -> %s", b->name, args, b->return_type);
}

// ---- Syntax Highlighting Tokenizer ----

u32 yscript_analysis_tokenize(const char* source, u64 length, YSCRIPT_HIGHLIGHT_SPAN* out_spans, u32 max_spans) {
    if (!source || length == 0) return 0;
    YSCRIPT_LEXER lex;
    yscript_lexer_init(&lex, source, length);
    u32 count = 0;
    YSCRIPT_TOKEN tok = yscript_lexer_next(&lex);
    while (tok.kind != YTOK_EOF) {
        if (tok.kind == YTOK_NEWLINE) {
            tok = yscript_lexer_next(&lex);
            continue;
        }
        YSCRIPT_TOKEN next = yscript_lexer_next(&lex);
        E_YSCRIPT_HIGHLIGHT_KIND kind = YSCRIPT_HL_PLAIN;
        u32 off = tok.span.offset;
        u32 len = tok.span.length;
        u32 line = tok.span.line;
        u32 col = tok.span.column;

        if (tok.kind == YTOK_AT && next.kind == YTOK_IDENT) {
            // Merge `@attr` into a single attribute highlight span.
            kind = YSCRIPT_HL_ATTRIBUTE;
            len = (next.span.offset + next.span.length) - off;
            next = yscript_lexer_next(&lex);
        } else {
            switch (tok.kind) {
                case YTOK_COMMENT:
                    kind = YSCRIPT_HL_COMMENT;
                    break;
                case YTOK_VAR:
                case YTOK_CONST:
                case YTOK_FUNC:
                case YTOK_IF:
                case YTOK_ELSE:
                case YTOK_WHILE:
                case YTOK_FOR:
                case YTOK_RETURN:
                case YTOK_BREAK:
                case YTOK_CONTINUE:
                case YTOK_TRUE:
                case YTOK_FALSE:
                    kind = YSCRIPT_HL_KEYWORD;
                    break;
                case YTOK_INT:
                case YTOK_FLOAT:
                    kind = YSCRIPT_HL_NUMBER;
                    break;
                case YTOK_STRING:
                    kind = YSCRIPT_HL_STRING;
                    break;
                case YTOK_ERROR:
                    kind = YSCRIPT_HL_ERROR;
                    break;
                case YTOK_IDENT: {
                    const char* s = source + off;
                    if (str_eq_n(s, len, "self")) kind = YSCRIPT_HL_KEYWORD;
                    else if (is_type_name_str(s, len) || is_namespace_str(s, len)) kind = YSCRIPT_HL_TYPE;
                    else if (is_builtin_fn_str(s, len)) kind = YSCRIPT_HL_BUILTIN;
                    else if (next.kind == YTOK_LPAREN) kind = YSCRIPT_HL_FUNCTION;
                    else kind = YSCRIPT_HL_PLAIN;
                    break;
                }
                case YTOK_PLUS:
                case YTOK_MINUS:
                case YTOK_STAR:
                case YTOK_SLASH:
                case YTOK_PERCENT:
                case YTOK_ASSIGN:
                case YTOK_PLUS_ASSIGN:
                case YTOK_MINUS_ASSIGN:
                case YTOK_STAR_ASSIGN:
                case YTOK_SLASH_ASSIGN:
                case YTOK_EQ:
                case YTOK_NE:
                case YTOK_LT:
                case YTOK_LE:
                case YTOK_GT:
                case YTOK_GE:
                case YTOK_AND:
                case YTOK_OR:
                case YTOK_BANG:
                case YTOK_ARROW:
                case YTOK_AT:
                    kind = YSCRIPT_HL_OPERATOR;
                    break;
                default:
                    kind = YSCRIPT_HL_PLAIN;
                    break;
            }
        }

        if (kind != YSCRIPT_HL_PLAIN) {
            if (out_spans && count < max_spans) {
                out_spans[count] = (YSCRIPT_HIGHLIGHT_SPAN){
                    .offset = off,
                    .length = len,
                    .line = line,
                    .column = col,
                    .kind = kind,
                };
            }
            ++count;
        }
        tok = next;
    }
    return count;
}

// ---- External API Catalog ----

static b8 grow_array_gen(const ALLOCATOR* alloc, void** ptr, u32* cap, u64 elem_sz, u64 align, u32 needed) {
    if (needed <= *cap) return true;
    u32 ncap = *cap ? *cap * 2U : 16U;
    while (ncap < needed) ncap *= 2U;
    void* next = allocator_reallocate(alloc, *ptr, (u64)(*cap) * elem_sz, (u64)ncap * elem_sz, align, MEMORY_TAG_GAME);
    if (!next) return false;
    *ptr = next;
    *cap = ncap;
    return true;
}

static const char* yprop_type_name(E_YPROPERTY_TYPE t) {
    switch (t) {
        case YPROPERTY_TYPE_BOOL: return "bool";
        case YPROPERTY_TYPE_I32:
        case YPROPERTY_TYPE_U32: return "int";
        case YPROPERTY_TYPE_I64:
        case YPROPERTY_TYPE_U64: return "int64";
        case YPROPERTY_TYPE_F32: return "float";
        case YPROPERTY_TYPE_F64: return "float64";
        case YPROPERTY_TYPE_VEC2: return "Vector2";
        case YPROPERTY_TYPE_VEC3: return "Vector3";
        case YPROPERTY_TYPE_VEC4: return "Vector4";
        case YPROPERTY_TYPE_QUAT: return "Quat";
        case YPROPERTY_TYPE_COLOR: return "Color";
        case YPROPERTY_TYPE_STRING: return "string";
        case YPROPERTY_TYPE_YNAME: return "Name";
        case YPROPERTY_TYPE_ENTITY_HANDLE: return "Entity";
        default: return "any";
    }
}

void yscript_api_catalog_init(YSCRIPT_API_CATALOG* cat, const ALLOCATOR* alloc) {
    if (!cat) return;
    memset(cat, 0, sizeof(*cat));
    cat->alloc = alloc ? *alloc : allocator_heap(MEMORY_TAG_GAME);
}

void yscript_api_catalog_clear(YSCRIPT_API_CATALOG* cat) {
    if (!cat) return;
    for (u32 i = 0; i < cat->component_count; ++i) {
        allocator_free(&cat->alloc, cat->components[i].props, (u64)cat->components[i].prop_cap * sizeof(YSCRIPT_API_PROP));
    }
    allocator_free(&cat->alloc, cat->components, (u64)cat->component_cap * sizeof(YSCRIPT_API_COMPONENT));
    allocator_free(&cat->alloc, cat->funcs, (u64)cat->func_cap * sizeof(YSCRIPT_API_FUNC));
    cat->components = 0;
    cat->component_count = cat->component_cap = 0;
    cat->funcs = 0;
    cat->func_count = cat->func_cap = 0;
}

void yscript_api_catalog_destroy(YSCRIPT_API_CATALOG* cat) {
    yscript_api_catalog_clear(cat);
}

static YSCRIPT_API_COMPONENT* catalog_get_or_add_comp(YSCRIPT_API_CATALOG* cat, const char* name, const char* doc) {
    for (u32 i = 0; i < cat->component_count; ++i) {
        if (strcmp(cat->components[i].name, name) == 0) {
            if (doc && doc[0] && !cat->components[i].doc[0]) {
                snprintf(cat->components[i].doc, sizeof(cat->components[i].doc), "%s", doc);
            }
            return &cat->components[i];
        }
    }
    if (!grow_array_gen(&cat->alloc, (void**)&cat->components, &cat->component_cap, sizeof(YSCRIPT_API_COMPONENT), _Alignof(YSCRIPT_API_COMPONENT), cat->component_count + 1U)) {
        return 0;
    }
    YSCRIPT_API_COMPONENT* c = &cat->components[cat->component_count++];
    memset(c, 0, sizeof(*c));
    snprintf(c->name, sizeof(c->name), "%s", name);
    if (doc && doc[0]) snprintf(c->doc, sizeof(c->doc), "%s", doc);
    return c;
}

static void comp_add_prop(YSCRIPT_API_CATALOG* cat, YSCRIPT_API_COMPONENT* c, const YSCRIPT_API_PROP* prop) {
    for (u32 i = 0; i < c->prop_count; ++i) {
        if (strcmp(c->props[i].name, prop->name) == 0) {
            c->props[i] = *prop;
            return;
        }
    }
    if (!grow_array_gen(&cat->alloc, (void**)&c->props, &c->prop_cap, sizeof(YSCRIPT_API_PROP), _Alignof(YSCRIPT_API_PROP), c->prop_count + 1U)) {
        return;
    }
    c->props[c->prop_count++] = *prop;
}

static void catalog_add_func(YSCRIPT_API_CATALOG* cat, const YSCRIPT_API_FUNC* fn) {
    for (u32 i = 0; i < cat->func_count; ++i) {
        if (strcmp(cat->funcs[i].name, fn->name) == 0) {
            cat->funcs[i] = *fn;
            return;
        }
    }
    if (!grow_array_gen(&cat->alloc, (void**)&cat->funcs, &cat->func_cap, sizeof(YSCRIPT_API_FUNC), _Alignof(YSCRIPT_API_FUNC), cat->func_count + 1U)) {
        return;
    }
    cat->funcs[cat->func_count++] = *fn;
}

u32 yscript_api_catalog_load_world(YSCRIPT_API_CATALOG* cat, const YWORLD* world) {
    if (!cat || !world) return 0;
    const u32 count = yworld_component_count(world);
    u32 loaded = 0;
    for (u32 id = 1U; id <= count; ++id) {
        const COMPONENT_DESC* desc = yworld_component_desc(world, id);
        if (!desc || !desc->name || !desc->name[0]) continue;
        YSCRIPT_API_COMPONENT* c = catalog_get_or_add_comp(cat, desc->name, desc->description ? desc->description : "");
        if (!c) continue;
        if (desc->properties && desc->properties->properties) {
            for (u32 p = 0; p < desc->properties->property_count; ++p) {
                const YPROPERTY_DESC* pd = &desc->properties->properties[p];
                if (!pd->name || !pd->name[0]) continue;
                YSCRIPT_API_PROP ap = {.is_readonly = (pd->flags & YPROP_READONLY) != 0};
                snprintf(ap.name, sizeof(ap.name), "%s", pd->name);
                snprintf(ap.type_name, sizeof(ap.type_name), "%s", yprop_type_name(pd->type));
                if (pd->tooltip && pd->tooltip[0]) snprintf(ap.doc, sizeof(ap.doc), "%s", pd->tooltip);
                else if (pd->max > pd->min) snprintf(ap.doc, sizeof(ap.doc), "Range [%.3g, %.3g]", pd->min, pd->max);
                comp_add_prop(cat, c, &ap);
            }
        }
        ++loaded;
    }
    return loaded;
}

// Minimal zero-dependency JSON scanner for `.ywmaa/yscript_api.json`.
typedef struct JSCAN {
    const char* s;
    u64 len;
    u64 pos;
} JSCAN;

static void jskip(JSCAN* j) {
    while (j->pos < j->len) {
        char c = j->s[j->pos];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++j->pos;
        else break;
    }
}

static b8 jexpect(JSCAN* j, char ch) {
    jskip(j);
    if (j->pos < j->len && j->s[j->pos] == ch) { ++j->pos; return true; }
    return false;
}

static b8 jread_string(JSCAN* j, char* out, u32 cap) {
    jskip(j);
    if (j->pos >= j->len || j->s[j->pos] != '"') return false;
    ++j->pos;
    u32 n = 0;
    while (j->pos < j->len) {
        char c = j->s[j->pos++];
        if (c == '\\' && j->pos < j->len) {
            char e = j->s[j->pos++];
            switch (e) {
                case 'n': c = '\n'; break;
                case 't': c = '\t'; break;
                case 'r': c = '\r'; break;
                default: c = e; break;
            }
        } else if (c == '"') {
            if (out && cap > 0) out[n] = '\0';
            return true;
        }
        if (out && n + 1U < cap) out[n++] = c;
    }
    if (out && cap > 0) out[n] = '\0';
    return false;
}

static void jskip_value(JSCAN* j) {
    jskip(j);
    if (j->pos >= j->len) return;
    char c = j->s[j->pos];
    if (c == '"') { (void)jread_string(j, 0, 0); return; }
    if (c == '{' || c == '[') {
        char open = c, close = (c == '{') ? '}' : ']';
        int depth = 0;
        while (j->pos < j->len) {
            char ch = j->s[j->pos++];
            if (ch == '"') {
                --j->pos;
                (void)jread_string(j, 0, 0);
            } else if (ch == open) ++depth;
            else if (ch == close && --depth == 0) return;
        }
        return;
    }
    while (j->pos < j->len) {
        char ch = j->s[j->pos];
        if (ch == ',' || ch == '}' || ch == ']' || ch == ' ' || ch == '\n' || ch == '\r' || ch == '\t') break;
        ++j->pos;
    }
}

static b8 jread_bool(JSCAN* j, b8* out) {
    jskip(j);
    if (j->pos + 4U <= j->len && memcmp(j->s + j->pos, "true", 4) == 0) { j->pos += 4U; if (out) *out = true; return true; }
    if (j->pos + 5U <= j->len && memcmp(j->s + j->pos, "false", 5) == 0) { j->pos += 5U; if (out) *out = false; return true; }
    jskip_value(j);
    return false;
}

static void jparse_prop(JSCAN* j, YSCRIPT_API_CATALOG* cat, YSCRIPT_API_COMPONENT* c) {
    if (!jexpect(j, '{')) { jskip_value(j); return; }
    YSCRIPT_API_PROP p = {0};
    while (j->pos < j->len) {
        jskip(j);
        if (j->pos < j->len && j->s[j->pos] == '}') { ++j->pos; break; }
        char key[64] = {0};
        if (!jread_string(j, key, sizeof(key)) || !jexpect(j, ':')) break;
        if (strcmp(key, "name") == 0) (void)jread_string(j, p.name, sizeof(p.name));
        else if (strcmp(key, "type") == 0) (void)jread_string(j, p.type_name, sizeof(p.type_name));
        else if (strcmp(key, "doc") == 0 || strcmp(key, "tooltip") == 0) (void)jread_string(j, p.doc, sizeof(p.doc));
        else if (strcmp(key, "readonly") == 0) (void)jread_bool(j, &p.is_readonly);
        else jskip_value(j);
        jskip(j);
        if (j->pos < j->len && j->s[j->pos] == ',') ++j->pos;
    }
    if (p.name[0]) comp_add_prop(cat, c, &p);
}

static void jparse_comp(JSCAN* j, YSCRIPT_API_CATALOG* cat) {
    if (!jexpect(j, '{')) { jskip_value(j); return; }
    char name[64] = {0}, doc[160] = {0};
    // Allow properties before name by buffering props temporarily.
    YSCRIPT_API_PROP tmp_props[32];
    u32 tmp_count = 0;
    while (j->pos < j->len) {
        jskip(j);
        if (j->pos < j->len && j->s[j->pos] == '}') { ++j->pos; break; }
        char key[64] = {0};
        if (!jread_string(j, key, sizeof(key)) || !jexpect(j, ':')) break;
        if (strcmp(key, "name") == 0) (void)jread_string(j, name, sizeof(name));
        else if (strcmp(key, "doc") == 0) (void)jread_string(j, doc, sizeof(doc));
        else if (strcmp(key, "properties") == 0 || strcmp(key, "props") == 0) {
            if (jexpect(j, '[')) {
                while (j->pos < j->len) {
                    jskip(j);
                    if (j->pos < j->len && j->s[j->pos] == ']') { ++j->pos; break; }
                    if (name[0]) {
                        YSCRIPT_API_COMPONENT* c = catalog_get_or_add_comp(cat, name, doc);
                        if (c) jparse_prop(j, cat, c);
                        else jskip_value(j);
                    } else if (tmp_count < 32U && jexpect(j, '{')) {
                        YSCRIPT_API_PROP* p = &tmp_props[tmp_count++];
                        memset(p, 0, sizeof(*p));
                        while (j->pos < j->len) {
                            jskip(j);
                            if (j->pos < j->len && j->s[j->pos] == '}') { ++j->pos; break; }
                            char pk[64] = {0};
                            if (!jread_string(j, pk, sizeof(pk)) || !jexpect(j, ':')) break;
                            if (strcmp(pk, "name") == 0) (void)jread_string(j, p->name, sizeof(p->name));
                            else if (strcmp(pk, "type") == 0) (void)jread_string(j, p->type_name, sizeof(p->type_name));
                            else if (strcmp(pk, "doc") == 0 || strcmp(pk, "tooltip") == 0) (void)jread_string(j, p->doc, sizeof(p->doc));
                            else if (strcmp(pk, "readonly") == 0) (void)jread_bool(j, &p->is_readonly);
                            else jskip_value(j);
                            jskip(j);
                            if (j->pos < j->len && j->s[j->pos] == ',') ++j->pos;
                        }
                    } else {
                        jskip_value(j);
                    }
                    jskip(j);
                    if (j->pos < j->len && j->s[j->pos] == ',') ++j->pos;
                }
            } else {
                jskip_value(j);
            }
        } else {
            jskip_value(j);
        }
        jskip(j);
        if (j->pos < j->len && j->s[j->pos] == ',') ++j->pos;
    }
    if (name[0]) {
        YSCRIPT_API_COMPONENT* c = catalog_get_or_add_comp(cat, name, doc);
        if (c) {
            for (u32 i = 0; i < tmp_count; ++i) {
                if (tmp_props[i].name[0]) comp_add_prop(cat, c, &tmp_props[i]);
            }
        }
    }
}

static void jparse_func(JSCAN* j, YSCRIPT_API_CATALOG* cat) {
    if (!jexpect(j, '{')) { jskip_value(j); return; }
    YSCRIPT_API_FUNC fn = {0};
    while (j->pos < j->len) {
        jskip(j);
        if (j->pos < j->len && j->s[j->pos] == '}') { ++j->pos; break; }
        char key[64] = {0};
        if (!jread_string(j, key, sizeof(key)) || !jexpect(j, ':')) break;
        if (strcmp(key, "name") == 0) (void)jread_string(j, fn.name, sizeof(fn.name));
        else if (strcmp(key, "signature") == 0) (void)jread_string(j, fn.signature, sizeof(fn.signature));
        else if (strcmp(key, "return_type") == 0 || strcmp(key, "returns") == 0) (void)jread_string(j, fn.return_type, sizeof(fn.return_type));
        else if (strcmp(key, "doc") == 0) (void)jread_string(j, fn.doc, sizeof(fn.doc));
        else if (strcmp(key, "params") == 0) {
            if (jexpect(j, '[')) {
                while (j->pos < j->len) {
                    jskip(j);
                    if (j->pos < j->len && j->s[j->pos] == ']') { ++j->pos; break; }
                    if (j->s[j->pos] == '"') {
                        char pbuf[64] = {0};
                        (void)jread_string(j, pbuf, sizeof(pbuf));
                        if (fn.param_count < 6U) {
                            char* colon = strchr(pbuf, ':');
                            if (colon) {
                                *colon = '\0';
                                snprintf(fn.param_names[fn.param_count], 32, "%s", pbuf);
                                const char* t = colon + 1;
                                while (*t == ' ') ++t;
                                snprintf(fn.param_types[fn.param_count], 32, "%s", t);
                            } else {
                                snprintf(fn.param_names[fn.param_count], 32, "%s", pbuf);
                            }
                            ++fn.param_count;
                        }
                    } else if (jexpect(j, '{')) {
                        char pn[32] = {0}, pt[32] = {0};
                        while (j->pos < j->len) {
                            jskip(j);
                            if (j->pos < j->len && j->s[j->pos] == '}') { ++j->pos; break; }
                            char pk[32] = {0};
                            if (!jread_string(j, pk, sizeof(pk)) || !jexpect(j, ':')) break;
                            if (strcmp(pk, "name") == 0) (void)jread_string(j, pn, sizeof(pn));
                            else if (strcmp(pk, "type") == 0) (void)jread_string(j, pt, sizeof(pt));
                            else jskip_value(j);
                            jskip(j);
                            if (j->pos < j->len && j->s[j->pos] == ',') ++j->pos;
                        }
                        if (fn.param_count < 6U && pn[0]) {
                            snprintf(fn.param_names[fn.param_count], 32, "%s", pn);
                            snprintf(fn.param_types[fn.param_count], 32, "%s", pt);
                            ++fn.param_count;
                        }
                    } else {
                        jskip_value(j);
                    }
                    jskip(j);
                    if (j->pos < j->len && j->s[j->pos] == ',') ++j->pos;
                }
            } else {
                jskip_value(j);
            }
        } else {
            jskip_value(j);
        }
        jskip(j);
        if (j->pos < j->len && j->s[j->pos] == ',') ++j->pos;
    }
    if (fn.name[0]) {
        if (!fn.signature[0]) {
            char args[128];
            args[0] = '\0';
            u32 pos = 0;
            for (u32 i = 0; i < fn.param_count; ++i) {
                int n = snprintf(args + pos, sizeof(args) - pos, "%s%s%s%s", i > 0 ? ", " : "", fn.param_names[i], fn.param_types[i][0] ? ": " : "", fn.param_types[i]);
                if (n > 0 && (u32)n < sizeof(args) - pos) pos += (u32)n;
            }
            if (fn.return_type[0] && strcmp(fn.return_type, "void") != 0) snprintf(fn.signature, sizeof(fn.signature), "%s(%s) -> %s", fn.name, args, fn.return_type);
            else snprintf(fn.signature, sizeof(fn.signature), "%s(%s)", fn.name, args);
        }
        catalog_add_func(cat, &fn);
    }
}

b8 yscript_api_catalog_load_json(YSCRIPT_API_CATALOG* cat, const char* json, u64 length) {
    if (!cat || !json || length == 0) return false;
    JSCAN j = {.s = json, .len = length, .pos = 0};
    if (!jexpect(&j, '{')) return false;
    while (j.pos < j.len) {
        jskip(&j);
        if (j.pos < j.len && j.s[j.pos] == '}') return true;
        char key[64] = {0};
        if (!jread_string(&j, key, sizeof(key)) || !jexpect(&j, ':')) return false;
        if (strcmp(key, "components") == 0) {
            if (!jexpect(&j, '[')) return false;
            while (j.pos < j.len) {
                jskip(&j);
                if (j.pos < j.len && j.s[j.pos] == ']') { ++j.pos; break; }
                jparse_comp(&j, cat);
                jskip(&j);
                if (j.pos < j.len && j.s[j.pos] == ',') ++j.pos;
            }
        } else if (strcmp(key, "functions") == 0 || strcmp(key, "builtins") == 0) {
            if (!jexpect(&j, '[')) return false;
            while (j.pos < j.len) {
                jskip(&j);
                if (j.pos < j.len && j.s[j.pos] == ']') { ++j.pos; break; }
                jparse_func(&j, cat);
                jskip(&j);
                if (j.pos < j.len && j.s[j.pos] == ',') ++j.pos;
            }
        } else {
            jskip_value(&j);
        }
        jskip(&j);
        if (j.pos < j.len && j.s[j.pos] == ',') ++j.pos;
    }
    return true;
}

b8 yscript_api_catalog_load_file(YSCRIPT_API_CATALOG* cat, const char* path) {
    if (!cat || !path || !path[0] || !filesystem_exists(path)) return false;
    u64 size = 0;
    char* data = filesystem_read_file(path, &size);
    if (!data) return false;
    b8 ok = yscript_api_catalog_load_json(cat, data, size);
    yfree(data);
    return ok;
}

// ---- Document Analysis ----

struct YSCRIPT_DOC_ANALYSIS {
    ALLOCATOR alloc;
    char* source;
    u64 length;

    YSCRIPT_ANALYSIS_DIAG* diags;
    u32 diag_count;
    u32 diag_cap;

    YSCRIPT_SYMBOL* syms;
    u32 sym_count;
    u32 sym_cap;
};

static void doc_add_diag(YSCRIPT_DOC_ANALYSIS* doc, const YSCRIPT_ANALYSIS_DIAG* d) {
    if (!grow_array_gen(&doc->alloc, (void**)&doc->diags, &doc->diag_cap, sizeof(YSCRIPT_ANALYSIS_DIAG), _Alignof(YSCRIPT_ANALYSIS_DIAG), doc->diag_count + 1U)) return;
    doc->diags[doc->diag_count++] = *d;
}

static void doc_add_sym(YSCRIPT_DOC_ANALYSIS* doc, const YSCRIPT_SYMBOL* s) {
    if (!s->name[0]) return;
    if (!grow_array_gen(&doc->alloc, (void**)&doc->syms, &doc->sym_cap, sizeof(YSCRIPT_SYMBOL), _Alignof(YSCRIPT_SYMBOL), doc->sym_count + 1U)) return;
    doc->syms[doc->sym_count++] = *s;
}

static void span_copy(const YSCRIPT_AST* ast, YSCRIPT_SPAN sp, char* out, u32 cap) {
    u32 n = sp.length < cap - 1U ? sp.length : cap - 1U;
    if (n > 0 && ast->source) memcpy(out, ast->source + sp.offset, n);
    out[n] = '\0';
}

static const char* infer_expr_type(const YSCRIPT_AST* ast, u32 node_idx) {
    if (node_idx == YSCRIPT_AST_NONE || node_idx >= ast->node_count) return "";
    const YSCRIPT_NODE* n = &ast->nodes[node_idx];
    switch (n->kind) {
        case YNODE_LIT_INT: return "int";
        case YNODE_LIT_FLOAT: return "float";
        case YNODE_LIT_BOOL: return "bool";
        case YNODE_LIT_STRING: return "string";
        case YNODE_ARRAY_LIT: return "Array";
        case YNODE_GROUP: return n->child_count >= 1U ? infer_expr_type(ast, ast->children[n->child_start]) : "";
        case YNODE_CALL: {
            if (n->child_count < 1U) return "";
            const YSCRIPT_NODE* cn = &ast->nodes[ast->children[n->child_start]];
            char cname[64];
            if (cn->kind == YNODE_IDENT) {
                span_copy(ast, cn->name, cname, sizeof(cname));
            } else if (cn->kind == YNODE_FIELD && cn->child_count >= 1U) {
                const YSCRIPT_NODE* obj = &ast->nodes[ast->children[cn->child_start]];
                if (obj->kind != YNODE_IDENT) return "";
                char ns[32], m[32];
                span_copy(ast, obj->name, ns, sizeof(ns));
                span_copy(ast, cn->name, m, sizeof(m));
                snprintf(cname, sizeof(cname), "%s.%s", ns, m);
            } else {
                return "";
            }
            const BUILTIN_META* bm = find_builtin(cname);
            return bm ? bm->return_type : "";
        }
        default: return "";
    }
}

static void collect_block_syms(YSCRIPT_DOC_ANALYSIS* doc, const YSCRIPT_AST* ast, u32 blk_idx, u32 scope_start, u32 scope_end) {
    if (blk_idx == YSCRIPT_AST_NONE || blk_idx >= ast->node_count) return;
    const YSCRIPT_NODE* blk = &ast->nodes[blk_idx];
    for (u32 i = 0; i < blk->child_count; ++i) {
        u32 ci = ast->children[blk->child_start + i];
        const YSCRIPT_NODE* n = &ast->nodes[ci];
        if (n->kind == YNODE_VAR_DECL || n->kind == YNODE_CONST_DECL) {
            YSCRIPT_SYMBOL sym = {
                .kind = (n->kind == YNODE_CONST_DECL) ? YSCRIPT_SYM_LOCAL_CONST : YSCRIPT_SYM_LOCAL_VAR,
                .scope_start = scope_start,
                .scope_end = scope_end,
                .decl_line = n->span.line,
                .decl_offset = n->name.offset,
            };
            span_copy(ast, n->name, sym.name, sizeof(sym.name));
            if (n->type_name.length > 0) span_copy(ast, n->type_name, sym.type_name, sizeof(sym.type_name));
            else if (n->child_count >= 1U) snprintf(sym.type_name, sizeof(sym.type_name), "%s", infer_expr_type(ast, ast->children[n->child_start]));
            if (!sym.type_name[0]) snprintf(sym.type_name, sizeof(sym.type_name), "any");
            snprintf(sym.detail, sizeof(sym.detail), "%s %s: %s", n->kind == YNODE_CONST_DECL ? "const" : "var", sym.name, sym.type_name);
            doc_add_sym(doc, &sym);
        } else if (n->kind == YNODE_BLOCK) {
            collect_block_syms(doc, ast, ci, n->span.offset, n->span.offset + n->span.length);
        } else if (n->kind == YNODE_IF || n->kind == YNODE_WHILE) {
            for (u32 k = 1U; k < n->child_count; ++k) {
                u32 sub = ast->children[n->child_start + k];
                if (ast->nodes[sub].kind == YNODE_BLOCK) {
                    collect_block_syms(doc, ast, sub, ast->nodes[sub].span.offset, ast->nodes[sub].span.offset + ast->nodes[sub].span.length);
                } else if (ast->nodes[sub].kind == YNODE_IF) {
                    collect_block_syms(doc, ast, sub, ast->nodes[sub].span.offset, ast->nodes[sub].span.offset + ast->nodes[sub].span.length);
                }
            }
        } else if (n->kind == YNODE_FOR && n->child_count >= 4U) {
            u32 fs = n->span.offset, fe = n->span.offset + n->span.length;
            u32 init_n = ast->children[n->child_start];
            if (init_n != YSCRIPT_AST_NONE && (ast->nodes[init_n].kind == YNODE_VAR_DECL || ast->nodes[init_n].kind == YNODE_CONST_DECL)) {
                const YSCRIPT_NODE* in = &ast->nodes[init_n];
                YSCRIPT_SYMBOL sym = {.kind = YSCRIPT_SYM_LOCAL_VAR, .scope_start = fs, .scope_end = fe, .decl_line = in->span.line, .decl_offset = in->name.offset};
                span_copy(ast, in->name, sym.name, sizeof(sym.name));
                if (in->type_name.length > 0) span_copy(ast, in->type_name, sym.type_name, sizeof(sym.type_name));
                else snprintf(sym.type_name, sizeof(sym.type_name), "int");
                snprintf(sym.detail, sizeof(sym.detail), "var %s: %s", sym.name, sym.type_name);
                doc_add_sym(doc, &sym);
            }
            collect_block_syms(doc, ast, ast->children[n->child_start + 3U], fs, fe);
        }
    }
}

static void line_byte_span(const char* src, u64 len, u32 target_line, u32* out_off, u32* out_len) {
    u32 line = 1U;
    u64 start = 0;
    for (u64 i = 0; i < len && line < target_line; ++i) {
        if (src[i] == '\n') { ++line; start = i + 1U; }
    }
    u64 end = start;
    while (end < len && src[end] != '\n' && src[end] != '\r') ++end;
    while (start < end && (src[start] == ' ' || src[start] == '\t')) ++start;
    *out_off = (u32)start;
    *out_len = (end > start) ? (u32)(end - start) : 1U;
}

YSCRIPT_DOC_ANALYSIS* yscript_analysis_create(const char* source, u64 length, const ALLOCATOR* alloc_opt) {
    ALLOCATOR alloc = alloc_opt ? *alloc_opt : allocator_heap(MEMORY_TAG_GAME);
    YSCRIPT_DOC_ANALYSIS* doc = allocator_allocate(&alloc, sizeof(YSCRIPT_DOC_ANALYSIS), _Alignof(YSCRIPT_DOC_ANALYSIS), MEMORY_TAG_GAME);
    if (!doc) return 0;
    memset(doc, 0, sizeof(*doc));
    doc->alloc = alloc;
    doc->source = allocator_allocate(&alloc, length + 1U, 1, MEMORY_TAG_GAME);
    if (!doc->source) { allocator_free(&alloc, doc, sizeof(YSCRIPT_DOC_ANALYSIS)); return 0; }
    if (length > 0 && source) memcpy(doc->source, source, (size_t)length);
    doc->source[length] = '\0';
    doc->length = length;

    YSCRIPT_AST* ast = yscript_parse(doc->source, length, &alloc);
    if (!ast) return doc;

    // Collect parse diagnostics.
    for (u32 i = 0; i < ast->diagnostic_count; ++i) {
        const YSCRIPT_DIAG* d = &ast->diagnostics[i];
        u32 off = d->span.offset <= length ? d->span.offset : (u32)length;
        u32 dlen = d->span.length > 0 ? d->span.length : 1U;
        if ((u64)off + dlen > length) dlen = (off < length) ? (u32)(length - off) : 1U;
        YSCRIPT_ANALYSIS_DIAG ad = {.line = d->span.line ? d->span.line : 1U, .column = d->span.column ? d->span.column : 1U, .offset = off, .length = dlen};
        snprintf(ad.message, sizeof(ad.message), "%s", d->message);
        doc_add_diag(doc, &ad);
    }

    // Collect symbols from forgiving AST.
    if (ast->root != YSCRIPT_AST_NONE) {
        const YSCRIPT_NODE* root = &ast->nodes[ast->root];
        for (u32 i = 0; i < root->child_count; ++i) {
            const YSCRIPT_NODE* n = &ast->nodes[ast->children[root->child_start + i]];
            if (n->kind == YNODE_VAR_DECL || n->kind == YNODE_CONST_DECL) {
                YSCRIPT_SYMBOL sym = {
                    .kind = (n->kind == YNODE_CONST_DECL) ? YSCRIPT_SYM_GLOBAL_CONST : YSCRIPT_SYM_GLOBAL_VAR,
                    .scope_start = 0,
                    .scope_end = (u32)length,
                    .decl_line = n->span.line,
                    .decl_offset = n->name.offset,
                };
                span_copy(ast, n->name, sym.name, sizeof(sym.name));
                if (n->type_name.length > 0) span_copy(ast, n->type_name, sym.type_name, sizeof(sym.type_name));
                else if (n->child_count >= 1U) snprintf(sym.type_name, sizeof(sym.type_name), "%s", infer_expr_type(ast, ast->children[n->child_start]));
                if (!sym.type_name[0]) snprintf(sym.type_name, sizeof(sym.type_name), "any");
                snprintf(sym.detail, sizeof(sym.detail), "%s %s: %s", n->kind == YNODE_CONST_DECL ? "const" : "var", sym.name, sym.type_name);
                doc_add_sym(doc, &sym);
            } else if (n->kind == YNODE_FUNC_DECL) {
                YSCRIPT_SYMBOL fsym = {
                    .kind = YSCRIPT_SYM_FUNC,
                    .scope_start = 0,
                    .scope_end = (u32)length,
                    .decl_line = n->span.line,
                    .decl_offset = n->name.offset,
                };
                span_copy(ast, n->name, fsym.name, sizeof(fsym.name));
                if (n->type_name.length > 0) span_copy(ast, n->type_name, fsym.return_type, sizeof(fsym.return_type));
                else snprintf(fsym.return_type, sizeof(fsym.return_type), "void");

                u32 body_idx = (n->child_count >= 1U) ? ast->children[n->child_start + n->child_count - 1U] : YSCRIPT_AST_NONE;
                u32 fstart = n->span.offset;
                u32 fend = (body_idx != YSCRIPT_AST_NONE) ? (ast->nodes[body_idx].span.offset + ast->nodes[body_idx].span.length) : (n->span.offset + n->span.length);
                if (fend < fstart) fend = (u32)length;
                if (fend == (u32)length || i + 1U == root->child_count) fend = (u32)length;

                u32 pcount = (n->child_count >= 1U) ? (n->child_count - 1U) : 0U;
                char pbuf[96];
                pbuf[0] = '\0';
                u32 ppos = 0;
                for (u32 p = 0; p < pcount; ++p) {
                    const YSCRIPT_NODE* pn = &ast->nodes[ast->children[n->child_start + p]];
                    YSCRIPT_SYMBOL psym = {.kind = YSCRIPT_SYM_PARAM, .scope_start = fstart, .scope_end = fend, .decl_line = pn->span.line, .decl_offset = pn->name.offset};
                    span_copy(ast, pn->name, psym.name, sizeof(psym.name));
                    if (pn->type_name.length > 0) span_copy(ast, pn->type_name, psym.type_name, sizeof(psym.type_name));
                    else snprintf(psym.type_name, sizeof(psym.type_name), "any");
                    snprintf(psym.detail, sizeof(psym.detail), "param %s: %s", psym.name, psym.type_name);
                    doc_add_sym(doc, &psym);
                    if (fsym.param_count < 6U) {
                        snprintf(fsym.param_names[fsym.param_count], 32, "%s", psym.name);
                        snprintf(fsym.param_types[fsym.param_count], 32, "%s", psym.type_name);
                        ++fsym.param_count;
                    }
                    int wn = snprintf(pbuf + ppos, sizeof(pbuf) - ppos, "%s%s: %s", p > 0 ? ", " : "", psym.name, psym.type_name);
                    if (wn > 0 && (u32)wn < sizeof(pbuf) - ppos) ppos += (u32)wn;
                }
                snprintf(fsym.detail, sizeof(fsym.detail), "func %s(%s) -> %s", fsym.name, pbuf, fsym.return_type);
                doc_add_sym(doc, &fsym);

                if (body_idx != YSCRIPT_AST_NONE && ast->nodes[body_idx].kind == YNODE_BLOCK) {
                    collect_block_syms(doc, ast, body_idx, fstart, fend);
                }
            }
        }
    }

    // If parse succeeded cleanly, lower to YSCRIPT_IR for semantic diagnostics & type enrichment.
    if (ast->diagnostic_count == 0) {
        YSCRIPT_IR* ir = 0;
        char err[256] = {0};
        if (yscript_ir_lower_ast(ast, &alloc, &ir, err, sizeof(err)) && ir) {
            for (u32 g = 0; g < ir->global_count; ++g) {
                for (u32 s = 0; s < doc->sym_count; ++s) {
                    if ((doc->syms[s].kind == YSCRIPT_SYM_GLOBAL_VAR || doc->syms[s].kind == YSCRIPT_SYM_GLOBAL_CONST) &&
                        strcmp(doc->syms[s].name, ir->globals[g].name) == 0) {
                        snprintf(doc->syms[s].type_name, sizeof(doc->syms[s].type_name), "%s", yscript_ir_type_name(ir->globals[g].type));
                    }
                }
            }
            for (u32 f = 0; f < ir->func_count; ++f) {
                const YSCRIPT_IR_FUNC* fn = &ir->funcs[f];
                for (u32 l = 0; l < fn->local_count; ++l) {
                    const YSCRIPT_IR_LOCAL* loc = &ir->locals[fn->local_start + l];
                    for (u32 s = 0; s < doc->sym_count; ++s) {
                        if ((doc->syms[s].kind == YSCRIPT_SYM_LOCAL_VAR || doc->syms[s].kind == YSCRIPT_SYM_LOCAL_CONST) &&
                            doc->syms[s].decl_line == loc->decl_line && strcmp(doc->syms[s].name, loc->name) == 0) {
                            snprintf(doc->syms[s].type_name, sizeof(doc->syms[s].type_name), "%s", yscript_ir_type_name(loc->type));
                        }
                    }
                }
            }
            yscript_ir_destroy(ir);
        } else if (err[0]) {
            u32 line = 1U;
            const char* msg = err;
            if (strncmp(err, "line ", 5) == 0) {
                char* endp = 0;
                unsigned long parsed = strtoul(err + 5, &endp, 10);
                if (endp && *endp == ':') {
                    line = (u32)(parsed ? parsed : 1U);
                    msg = endp + 1;
                    while (*msg == ' ') ++msg;
                }
            }
            u32 off = 0, dlen = 1U;
            line_byte_span(doc->source, length, line, &off, &dlen);
            YSCRIPT_ANALYSIS_DIAG ad = {.line = line, .column = 1U, .offset = off, .length = dlen};
            snprintf(ad.message, sizeof(ad.message), "%s", msg);
            doc_add_diag(doc, &ad);
        }
    }

    yscript_ast_destroy(ast);
    return doc;
}

void yscript_analysis_destroy(YSCRIPT_DOC_ANALYSIS* doc) {
    if (!doc) return;
    ALLOCATOR alloc = doc->alloc;
    allocator_free(&alloc, doc->source, doc->length + 1U);
    allocator_free(&alloc, doc->diags, (u64)doc->diag_cap * sizeof(YSCRIPT_ANALYSIS_DIAG));
    allocator_free(&alloc, doc->syms, (u64)doc->sym_cap * sizeof(YSCRIPT_SYMBOL));
    allocator_free(&alloc, doc, sizeof(YSCRIPT_DOC_ANALYSIS));
}

u32 yscript_analysis_diagnostics(const YSCRIPT_DOC_ANALYSIS* doc, const YSCRIPT_ANALYSIS_DIAG** out_diags) {
    if (!doc) { if (out_diags) *out_diags = 0; return 0; }
    if (out_diags) *out_diags = doc->diags;
    return doc->diag_count;
}

u32 yscript_analysis_symbols(const YSCRIPT_DOC_ANALYSIS* doc, const YSCRIPT_SYMBOL** out_syms) {
    if (!doc) { if (out_syms) *out_syms = 0; return 0; }
    if (out_syms) *out_syms = doc->syms;
    return doc->sym_count;
}

// ---- Completion ----

static void push_comp(YSCRIPT_COMPLETION* items, u32* count, u32 max_items, const YSCRIPT_COMPLETION* c) {
    if (!items || max_items == 0 || c->score < 0) return;
    for (u32 i = 0; i < *count; ++i) {
        if (strcmp(items[i].label, c->label) == 0 && items[i].kind == c->kind) {
            if (c->score > items[i].score) items[i] = *c;
            return;
        }
    }
    if (*count < max_items) {
        items[(*count)++] = *c;
    } else {
        u32 worst = 0;
        for (u32 i = 1; i < *count; ++i) {
            if (items[i].score < items[worst].score) worst = i;
        }
        if (c->score > items[worst].score) items[worst] = *c;
    }
}

static void sort_comps(YSCRIPT_COMPLETION* items, u32 count) {
    for (u32 i = 1; i < count; ++i) {
        YSCRIPT_COMPLETION key = items[i];
        i32 j = (i32)i - 1;
        while (j >= 0 && (items[j].score < key.score || (items[j].score == key.score && strcmp(items[j].label, key.label) > 0))) {
            items[j + 1] = items[j];
            --j;
        }
        items[j + 1] = key;
    }
}

static const YSCRIPT_SYMBOL* find_sym_in_scope(const YSCRIPT_DOC_ANALYSIS* doc, const char* name, u32 cursor) {
    const YSCRIPT_SYMBOL* best = 0;
    for (u32 i = 0; i < doc->sym_count; ++i) {
        const YSCRIPT_SYMBOL* s = &doc->syms[i];
        if (cursor >= s->scope_start && cursor <= s->scope_end && strcmp(s->name, name) == 0) {
            if (!best || (s->scope_end - s->scope_start) <= (best->scope_end - best->scope_start)) best = s;
        }
    }
    return best;
}

static b8 detect_component_string_ctx(const char* src, u32 cursor, char* out_comp, u32 comp_cap, b8* out_is_prop, u32* out_rep_start, u32* out_rep_end) {
    // Check if cursor sits inside a string literal "..."
    u32 line_start = cursor;
    while (line_start > 0 && src[line_start - 1U] != '\n') --line_start;
    b8 in_str = false;
    u32 str_start = 0;
    for (u32 i = line_start; i < cursor; ++i) {
        if (src[i] == '"' && (i == 0 || src[i - 1U] != '\\')) {
            if (!in_str) { in_str = true; str_start = i + 1U; }
            else in_str = false;
        }
    }
    if (!in_str) return false;
    // Find enclosing '('
    int depth = 0;
    u32 comma_count = 0;
    u32 lparen = 0;
    b8 found = false;
    u32 args_pos[4] = {0};
    u32 scan_str = 0;
    for (u32 i = str_start - 1U; i > 0; --i) {
        char c = src[i - 1U];
        if (c == '"' && (i < 2U || src[i - 2U] != '\\')) { scan_str ^= 1U; continue; }
        if (scan_str) continue;
        if (c == ')') ++depth;
        else if (c == '(') {
            if (depth == 0) { lparen = i - 1U; found = true; break; }
            --depth;
        } else if (c == ',' && depth == 0) {
            if (comma_count < 4U) args_pos[comma_count] = i - 1U;
            ++comma_count;
        }
    }
    if (!found) return false;
    // Extract callee identifier immediately before '('
    u32 ce = lparen;
    while (ce > 0 && (src[ce - 1U] == ' ' || src[ce - 1U] == '\t')) --ce;
    u32 cs = ce;
    while (cs > 0 && is_ident_char(src[cs - 1U])) --cs;
    char callee[64];
    u32 clen = ce - cs;
    if (clen == 0 || clen >= sizeof(callee)) return false;
    memcpy(callee, src + cs, clen);
    callee[clen] = '\0';

    b8 is_comp_fn = strcmp(callee, "has_component") == 0 ||
                    strncmp(callee, "get_property_", 13) == 0 ||
                    strncmp(callee, "set_property_", 13) == 0;
    if (!is_comp_fn) return false;

    *out_rep_start = str_start;
    *out_rep_end = cursor;
    // Find closing quote if present on same line.
    u32 se = cursor;
    while (src[se] && src[se] != '"' && src[se] != '\n') ++se;
    if (src[se] == '"') *out_rep_end = cursor;

    if (comma_count == 0 || strcmp(callee, "has_component") == 0) {
        *out_is_prop = false;
        out_comp[0] = '\0';
        return true;
    }
    // Extract first string argument as component name.
    u32 search_start = lparen + 1U;
    u32 search_end = args_pos[0] > 0 ? args_pos[0] : (str_start - 1U);
    b8 got = false;
    for (u32 i = search_start; i < search_end; ++i) {
        if (src[i] == '"') {
            u32 s0 = i + 1U, s1 = s0;
            while (s1 < search_end && src[s1] != '"') ++s1;
            u32 n = s1 - s0;
            if (n >= comp_cap) n = comp_cap - 1U;
            memcpy(out_comp, src + s0, n);
            out_comp[n] = '\0';
            got = true;
            break;
        }
    }
    if (got && comma_count == 1U) {
        *out_is_prop = true;
        return true;
    }
    return false;
}

u32 yscript_analysis_complete(
    const YSCRIPT_DOC_ANALYSIS* doc,
    const YSCRIPT_API_CATALOG* api,
    u32 cursor_offset,
    YSCRIPT_COMPLETION* out_items,
    u32 max_items,
    u32* out_replace_start,
    u32* out_replace_end) {
    if (!doc || !out_items || max_items == 0) return 0;
    if (cursor_offset > (u32)doc->length) cursor_offset = (u32)doc->length;
    const char* src = doc->source;
    u32 count = 0;

    // 1. Component / property string literal completion inside has_component / get_property_* / set_property_*.
    char comp_ctx[64] = {0};
    b8 is_prop_ctx = false;
    u32 srep_s = cursor_offset, srep_e = cursor_offset;
    if (api && detect_component_string_ctx(src, cursor_offset, comp_ctx, sizeof(comp_ctx), &is_prop_ctx, &srep_s, &srep_e)) {
        char prefix[64] = {0};
        u32 plen = srep_e - srep_s;
        if (plen >= sizeof(prefix)) plen = sizeof(prefix) - 1U;
        if (plen > 0) memcpy(prefix, src + srep_s, plen);
        prefix[plen] = '\0';
        if (out_replace_start) *out_replace_start = srep_s;
        if (out_replace_end) *out_replace_end = cursor_offset;

        if (!is_prop_ctx) {
            for (u32 i = 0; i < api->component_count; ++i) {
                const YSCRIPT_API_COMPONENT* c = &api->components[i];
                i32 sc = match_score(c->name, prefix);
                if (sc >= 0) {
                    YSCRIPT_COMPLETION item = {.kind = YSCRIPT_SYM_COMPONENT, .score = sc + 30};
                    snprintf(item.label, sizeof(item.label), "%s", c->name);
                    snprintf(item.insert_text, sizeof(item.insert_text), "%s", c->name);
                    snprintf(item.detail, sizeof(item.detail), "component (%u props)", c->prop_count);
                    snprintf(item.doc, sizeof(item.doc), "%s", c->doc);
                    push_comp(out_items, &count, max_items, &item);
                }
            }
        } else {
            for (u32 i = 0; i < api->component_count; ++i) {
                const YSCRIPT_API_COMPONENT* c = &api->components[i];
                if (strcmp(c->name, comp_ctx) != 0) continue;
                for (u32 p = 0; p < c->prop_count; ++p) {
                    const YSCRIPT_API_PROP* pr = &c->props[p];
                    i32 sc = match_score(pr->name, prefix);
                    if (sc >= 0) {
                        YSCRIPT_COMPLETION item = {.kind = YSCRIPT_SYM_PROPERTY, .score = sc + 35};
                        snprintf(item.label, sizeof(item.label), "%s", pr->name);
                        snprintf(item.insert_text, sizeof(item.insert_text), "%s", pr->name);
                        snprintf(item.detail, sizeof(item.detail), "%s.%s: %s", c->name, pr->name, pr->type_name);
                        snprintf(item.doc, sizeof(item.doc), "%s", pr->doc);
                        push_comp(out_items, &count, max_items, &item);
                    }
                }
            }
        }
        sort_comps(out_items, count);
        return count;
    }

    // Identify prefix word immediately before cursor.
    u32 word_start = cursor_offset;
    while (word_start > 0 && is_ident_char(src[word_start - 1U])) --word_start;
    char prefix[64];
    u32 plen = cursor_offset - word_start;
    if (plen >= sizeof(prefix)) plen = sizeof(prefix) - 1U;
    if (plen > 0) memcpy(prefix, src + word_start, plen);
    prefix[plen] = '\0';

    if (out_replace_start) *out_replace_start = word_start;
    if (out_replace_end) *out_replace_end = cursor_offset;

    // 2. Attribute completion (`@prefix`).
    if (word_start > 0 && src[word_start - 1U] == '@') {
        for (u32 i = 0; i < g_attr_count; ++i) {
            i32 sc = match_score(g_attrs[i].name, prefix);
            if (sc >= 0) {
                YSCRIPT_COMPLETION item = {.kind = YSCRIPT_SYM_ATTRIBUTE, .score = sc + 40};
                snprintf(item.label, sizeof(item.label), "%s", g_attrs[i].name);
                snprintf(item.insert_text, sizeof(item.insert_text), "%s", g_attrs[i].name);
                snprintf(item.detail, sizeof(item.detail), "%s", g_attrs[i].detail);
                snprintf(item.doc, sizeof(item.doc), "%s", g_attrs[i].doc);
                push_comp(out_items, &count, max_items, &item);
            }
        }
        sort_comps(out_items, count);
        return count;
    }

    // 3. Member completion (`Receiver.prefix`).
    if (word_start > 0 && src[word_start - 1U] == '.') {
        u32 recv_end = word_start - 1U;
        u32 recv_start = recv_end;
        while (recv_start > 0 && is_ident_char(src[recv_start - 1U])) --recv_start;
        char recv[64];
        u32 rlen = recv_end - recv_start;
        if (rlen >= sizeof(recv)) rlen = sizeof(recv) - 1U;
        if (rlen > 0) memcpy(recv, src + recv_start, rlen);
        recv[rlen] = '\0';

        // Check namespaces (`Entity.`, `Input.`, `Physics.`, `Audio.`, `Events.`)
        char ns_dot[72];
        snprintf(ns_dot, sizeof(ns_dot), "%s.", recv);
        u64 ns_len = strlen(ns_dot);
        for (u32 i = 0; i < g_builtin_count; ++i) {
            if (strncmp(g_builtins[i].name, ns_dot, ns_len) == 0) {
                const char* meth = g_builtins[i].name + ns_len;
                i32 sc = match_score(meth, prefix);
                if (sc >= 0) {
                    YSCRIPT_COMPLETION item = {.kind = YSCRIPT_SYM_BUILTIN, .score = sc + 40};
                    snprintf(item.label, sizeof(item.label), "%s", meth);
                    snprintf(item.insert_text, sizeof(item.insert_text), "%s", meth);
                    build_builtin_sig(&g_builtins[i], item.detail, sizeof(item.detail));
                    snprintf(item.doc, sizeof(item.doc), "%s", g_builtins[i].doc);
                    push_comp(out_items, &count, max_items, &item);
                }
            }
        }
        // Check vector / color fields based on symbol type.
        const YSCRIPT_SYMBOL* rsym = find_sym_in_scope(doc, recv, cursor_offset);
        if (rsym) {
            const char* tn = rsym->type_name;
            const char* fields[4] = {0};
            u32 fc = 0;
            if (strcmp(tn, "Vector2") == 0 || strcmp(tn, "Vec2") == 0) { fields[0] = "x"; fields[1] = "y"; fc = 2; }
            else if (strcmp(tn, "Vector3") == 0 || strcmp(tn, "Vec3") == 0) { fields[0] = "x"; fields[1] = "y"; fields[2] = "z"; fc = 3; }
            else if (strcmp(tn, "Vector4") == 0 || strcmp(tn, "Vec4") == 0 || strcmp(tn, "Quat") == 0 || strcmp(tn, "Quaternion") == 0) { fields[0] = "x"; fields[1] = "y"; fields[2] = "z"; fields[3] = "w"; fc = 4; }
            else if (strcmp(tn, "Color") == 0) { fields[0] = "r"; fields[1] = "g"; fields[2] = "b"; fields[3] = "a"; fc = 4; }
            for (u32 f = 0; f < fc; ++f) {
                i32 sc = match_score(fields[f], prefix);
                if (sc >= 0) {
                    YSCRIPT_COMPLETION item = {.kind = YSCRIPT_SYM_PROPERTY, .score = sc + 35};
                    snprintf(item.label, sizeof(item.label), "%s", fields[f]);
                    snprintf(item.insert_text, sizeof(item.insert_text), "%s", fields[f]);
                    snprintf(item.detail, sizeof(item.detail), "%s.%s: float", tn, fields[f]);
                    snprintf(item.doc, sizeof(item.doc), "Component '%s' of %s.", fields[f], tn);
                    push_comp(out_items, &count, max_items, &item);
                }
            }
        }
        // Check external API component properties if receiver names a component.
        if (api) {
            for (u32 i = 0; i < api->component_count; ++i) {
                const YSCRIPT_API_COMPONENT* c = &api->components[i];
                if (strcmp(c->name, recv) != 0) continue;
                for (u32 p = 0; p < c->prop_count; ++p) {
                    i32 sc = match_score(c->props[p].name, prefix);
                    if (sc >= 0) {
                        YSCRIPT_COMPLETION item = {.kind = YSCRIPT_SYM_PROPERTY, .score = sc + 35};
                        snprintf(item.label, sizeof(item.label), "%s", c->props[p].name);
                        snprintf(item.insert_text, sizeof(item.insert_text), "%s", c->props[p].name);
                        snprintf(item.detail, sizeof(item.detail), "%s.%s: %s", c->name, c->props[p].name, c->props[p].type_name);
                        snprintf(item.doc, sizeof(item.doc), "%s", c->props[p].doc);
                        push_comp(out_items, &count, max_items, &item);
                    }
                }
            }
        }
        sort_comps(out_items, count);
        return count;
    }

    // 4. Type annotation context (`: prefix` or `-> prefix`).
    u32 ws = word_start;
    while (ws > 0 && (src[ws - 1U] == ' ' || src[ws - 1U] == '\t')) --ws;
    b8 is_type_ctx = (ws > 0 && src[ws - 1U] == ':') || (ws >= 2U && src[ws - 2U] == '-' && src[ws - 1U] == '>');
    if (is_type_ctx) {
        for (u32 i = 0; i < g_type_count; ++i) {
            i32 sc = match_score(g_types[i], prefix);
            if (sc >= 0) {
                YSCRIPT_COMPLETION item = {.kind = YSCRIPT_SYM_TYPE, .score = sc + 40};
                snprintf(item.label, sizeof(item.label), "%s", g_types[i]);
                snprintf(item.insert_text, sizeof(item.insert_text), "%s", g_types[i]);
                snprintf(item.detail, sizeof(item.detail), "type %s", g_types[i]);
                push_comp(out_items, &count, max_items, &item);
            }
        }
        sort_comps(out_items, count);
        return count;
    }

    // 5. General identifier completion: in-scope locals/params > globals/funcs > built-ins > namespaces > types > keywords > catalog.
    for (u32 i = 0; i < doc->sym_count; ++i) {
        const YSCRIPT_SYMBOL* s = &doc->syms[i];
        if (cursor_offset < s->scope_start || cursor_offset > s->scope_end) continue;
        i32 sc = match_score(s->name, prefix);
        if (sc < 0) continue;
        i32 bonus = (s->kind == YSCRIPT_SYM_LOCAL_VAR || s->kind == YSCRIPT_SYM_LOCAL_CONST || s->kind == YSCRIPT_SYM_PARAM) ? 50 : 35;
        YSCRIPT_COMPLETION item = {.kind = s->kind, .score = sc + bonus};
        snprintf(item.label, sizeof(item.label), "%s", s->name);
        snprintf(item.insert_text, sizeof(item.insert_text), "%s", s->name);
        snprintf(item.detail, sizeof(item.detail), "%s", s->detail);
        snprintf(item.doc, sizeof(item.doc), "%s", s->doc);
        push_comp(out_items, &count, max_items, &item);
    }

    for (u32 i = 0; i < g_builtin_count; ++i) {
        if (strchr(g_builtins[i].name, '.') != 0) continue;  // shown after Namespace.
        i32 sc = match_score(g_builtins[i].name, prefix);
        if (sc >= 0) {
            YSCRIPT_COMPLETION item = {.kind = YSCRIPT_SYM_BUILTIN, .score = sc + 20};
            snprintf(item.label, sizeof(item.label), "%s", g_builtins[i].name);
            snprintf(item.insert_text, sizeof(item.insert_text), "%s", g_builtins[i].name);
            build_builtin_sig(&g_builtins[i], item.detail, sizeof(item.detail));
            snprintf(item.doc, sizeof(item.doc), "%s", g_builtins[i].doc);
            push_comp(out_items, &count, max_items, &item);
        }
    }
    for (u32 i = 0; i < g_namespace_count; ++i) {
        i32 sc = match_score(g_namespaces[i], prefix);
        if (sc >= 0) {
            YSCRIPT_COMPLETION item = {.kind = YSCRIPT_SYM_NAMESPACE, .score = sc + 22};
            snprintf(item.label, sizeof(item.label), "%s", g_namespaces[i]);
            snprintf(item.insert_text, sizeof(item.insert_text), "%s", g_namespaces[i]);
            snprintf(item.detail, sizeof(item.detail), "namespace %s", g_namespaces[i]);
            snprintf(item.doc, sizeof(item.doc), "Built-in YScript %s API namespace.", g_namespaces[i]);
            push_comp(out_items, &count, max_items, &item);
        }
    }
    for (u32 i = 0; i < g_type_count; ++i) {
        i32 sc = match_score(g_types[i], prefix);
        if (sc >= 0) {
            YSCRIPT_COMPLETION item = {.kind = YSCRIPT_SYM_TYPE, .score = sc + 12};
            snprintf(item.label, sizeof(item.label), "%s", g_types[i]);
            snprintf(item.insert_text, sizeof(item.insert_text), "%s", g_types[i]);
            snprintf(item.detail, sizeof(item.detail), "type %s", g_types[i]);
            push_comp(out_items, &count, max_items, &item);
        }
    }
    for (u32 i = 0; i < g_keyword_count; ++i) {
        i32 sc = match_score(g_keywords[i], prefix);
        if (sc >= 0) {
            YSCRIPT_COMPLETION item = {.kind = YSCRIPT_SYM_KEYWORD, .score = sc + 8};
            snprintf(item.label, sizeof(item.label), "%s", g_keywords[i]);
            snprintf(item.insert_text, sizeof(item.insert_text), "%s", g_keywords[i]);
            snprintf(item.detail, sizeof(item.detail), "keyword");
            push_comp(out_items, &count, max_items, &item);
        }
    }
    if (api) {
        for (u32 i = 0; i < api->func_count; ++i) {
            const YSCRIPT_API_FUNC* fn = &api->funcs[i];
            if (strchr(fn->name, '.') != 0) continue;
            i32 sc = match_score(fn->name, prefix);
            if (sc >= 0) {
                YSCRIPT_COMPLETION item = {.kind = YSCRIPT_SYM_BUILTIN, .score = sc + 18};
                snprintf(item.label, sizeof(item.label), "%s", fn->name);
                snprintf(item.insert_text, sizeof(item.insert_text), "%s", fn->name);
                snprintf(item.detail, sizeof(item.detail), "%s", fn->signature);
                snprintf(item.doc, sizeof(item.doc), "%s", fn->doc);
                push_comp(out_items, &count, max_items, &item);
            }
        }
    }

    sort_comps(out_items, count);
    return count;
}

// ---- Hover Docs ----

static u32 line_at_offset(const char* src, u64 len, u32 offset) {
    u32 line = 1U;
    for (u32 i = 0; i < offset && (u64)i < len; ++i) {
        if (src[i] == '\n') ++line;
    }
    return line;
}

b8 yscript_analysis_hover(const YSCRIPT_DOC_ANALYSIS* doc, const YSCRIPT_API_CATALOG* api, u32 byte_offset, YSCRIPT_HOVER_INFO* out_hover) {
    if (!doc || !out_hover || doc->length == 0) return false;
    if (byte_offset >= (u32)doc->length) byte_offset = (u32)doc->length - 1U;
    const char* src = doc->source;
    if (!is_ident_char(src[byte_offset])) {
        if (byte_offset > 0 && is_ident_char(src[byte_offset - 1U])) --byte_offset;
        else return false;
    }

    u32 start = byte_offset, end = byte_offset;
    while (start > 0 && is_ident_char(src[start - 1U])) --start;
    while ((u64)end < doc->length && is_ident_char(src[end])) ++end;
    if (end <= start) return false;

    char word[64];
    u32 wlen = end - start;
    if (wlen >= sizeof(word)) wlen = sizeof(word) - 1U;
    memcpy(word, src + start, wlen);
    word[wlen] = '\0';

    memset(out_hover, 0, sizeof(*out_hover));
    out_hover->offset = start;
    out_hover->length = end - start;
    out_hover->line = line_at_offset(src, doc->length, start);

    // Check attribute `@word`
    if (start > 0 && src[start - 1U] == '@') {
        for (u32 i = 0; i < g_attr_count; ++i) {
            if (strcmp(g_attrs[i].name, word) == 0) {
                out_hover->kind = YSCRIPT_SYM_ATTRIBUTE;
                out_hover->offset = start - 1U;
                out_hover->length = (end - start) + 1U;
                snprintf(out_hover->title, sizeof(out_hover->title), "%s", g_attrs[i].detail);
                snprintf(out_hover->doc, sizeof(out_hover->doc), "%s", g_attrs[i].doc);
                return true;
            }
        }
    }

    // Check `Namespace.method`
    char qualified[128] = {0};
    if (start > 0 && src[start - 1U] == '.') {
        u32 re = start - 1U, rs = re;
        while (rs > 0 && is_ident_char(src[rs - 1U])) --rs;
        if (re > rs) {
            char ns[64];
            u32 nlen = re - rs;
            if (nlen >= sizeof(ns)) nlen = sizeof(ns) - 1U;
            memcpy(ns, src + rs, nlen);
            ns[nlen] = '\0';
            snprintf(qualified, sizeof(qualified), "%s.%s", ns, word);
            const BUILTIN_META* bm = find_builtin(qualified);
            if (bm) {
                out_hover->kind = YSCRIPT_SYM_BUILTIN;
                out_hover->offset = rs;
                out_hover->length = end - rs;
                build_builtin_sig(bm, out_hover->title, sizeof(out_hover->title));
                snprintf(out_hover->doc, sizeof(out_hover->doc), "%s", bm->doc);
                return true;
            }
            if (api) {
                for (u32 i = 0; i < api->component_count; ++i) {
                    if (strcmp(api->components[i].name, ns) != 0) continue;
                    for (u32 p = 0; p < api->components[i].prop_count; ++p) {
                        const YSCRIPT_API_PROP* pr = &api->components[i].props[p];
                        if (strcmp(pr->name, word) == 0) {
                            out_hover->kind = YSCRIPT_SYM_PROPERTY;
                            snprintf(out_hover->title, sizeof(out_hover->title), "%s.%s: %s", ns, pr->name, pr->type_name);
                            snprintf(out_hover->doc, sizeof(out_hover->doc), "%s", pr->doc);
                            return true;
                        }
                    }
                }
            }
        }
    }

    // Script symbol in scope
    const YSCRIPT_SYMBOL* sym = find_sym_in_scope(doc, word, start);
    if (sym) {
        out_hover->kind = sym->kind;
        snprintf(out_hover->title, sizeof(out_hover->title), "%s", sym->detail);
        snprintf(out_hover->doc, sizeof(out_hover->doc), "Declared on line %u.", sym->decl_line);
        return true;
    }

    // Built-in function / lifecycle hook / constructor
    const BUILTIN_META* bm = find_builtin(word);
    if (bm) {
        out_hover->kind = YSCRIPT_SYM_BUILTIN;
        build_builtin_sig(bm, out_hover->title, sizeof(out_hover->title));
        snprintf(out_hover->doc, sizeof(out_hover->doc), "%s", bm->doc);
        return true;
    }

    // Namespace
    if (is_namespace_str(word, wlen)) {
        out_hover->kind = YSCRIPT_SYM_NAMESPACE;
        snprintf(out_hover->title, sizeof(out_hover->title), "namespace %s", word);
        snprintf(out_hover->doc, sizeof(out_hover->doc), "Built-in YScript %s host API namespace.", word);
        return true;
    }

    // Type
    if (is_type_name_str(word, wlen)) {
        out_hover->kind = YSCRIPT_SYM_TYPE;
        snprintf(out_hover->title, sizeof(out_hover->title), "type %s", word);
        snprintf(out_hover->doc, sizeof(out_hover->doc), "Built-in YScript value type.");
        return true;
    }

    // External API catalog functions/components
    if (api) {
        for (u32 i = 0; i < api->func_count; ++i) {
            if (strcmp(api->funcs[i].name, word) == 0) {
                out_hover->kind = YSCRIPT_SYM_BUILTIN;
                snprintf(out_hover->title, sizeof(out_hover->title), "%s", api->funcs[i].signature);
                snprintf(out_hover->doc, sizeof(out_hover->doc), "%s", api->funcs[i].doc);
                return true;
            }
        }
        for (u32 i = 0; i < api->component_count; ++i) {
            if (strcmp(api->components[i].name, word) == 0) {
                out_hover->kind = YSCRIPT_SYM_COMPONENT;
                snprintf(out_hover->title, sizeof(out_hover->title), "component %s", api->components[i].name);
                snprintf(out_hover->doc, sizeof(out_hover->doc), "%s", api->components[i].doc);
                return true;
            }
        }
    }

    return false;
}

// ---- Signature Help ----

b8 yscript_analysis_signature_help(const YSCRIPT_DOC_ANALYSIS* doc, const YSCRIPT_API_CATALOG* api, u32 cursor_offset, YSCRIPT_SIGNATURE_HELP* out_sig) {
    if (!doc || !out_sig || doc->length == 0) return false;
    if (cursor_offset > (u32)doc->length) cursor_offset = (u32)doc->length;
    const char* src = doc->source;

    // Walk backward from cursor balancing ()/[] and skipping string literals.
    int paren_depth = 0;
    int bracket_depth = 0;
    u32 commas = 0;
    b8 in_str = false;
    u32 lparen = 0;
    b8 found = false;
    for (u32 i = cursor_offset; i > 0; --i) {
        char c = src[i - 1U];
        if (c == '"' && (i < 2U || src[i - 2U] != '\\')) { in_str = !in_str; continue; }
        if (in_str) continue;
        if (c == ')') ++paren_depth;
        else if (c == ']') ++bracket_depth;
        else if (c == '[') { if (bracket_depth > 0) --bracket_depth; }
        else if (c == '(') {
            if (paren_depth == 0 && bracket_depth == 0) { lparen = i - 1U; found = true; break; }
            if (paren_depth > 0) --paren_depth;
        } else if (c == ',' && paren_depth == 0 && bracket_depth == 0) {
            ++commas;
        } else if (c == ';' || c == '{' || c == '}') {
            return false;
        }
    }
    if (!found) return false;

    u32 ce = lparen;
    while (ce > 0 && (src[ce - 1U] == ' ' || src[ce - 1U] == '\t')) --ce;
    u32 cs = ce;
    while (cs > 0 && is_ident_char(src[cs - 1U])) --cs;
    if (cs == ce) return false;
    if (cs > 0 && src[cs - 1U] == '.') {
        u32 ns = cs - 1U;
        while (ns > 0 && is_ident_char(src[ns - 1U])) --ns;
        cs = ns;
    }
    char callee[64];
    u32 clen = ce - cs;
    if (clen >= sizeof(callee)) clen = sizeof(callee) - 1U;
    memcpy(callee, src + cs, clen);
    callee[clen] = '\0';

    memset(out_sig, 0, sizeof(*out_sig));
    snprintf(out_sig->callee, sizeof(out_sig->callee), "%s", callee);
    out_sig->active_param = commas;

    // 1. Script function
    for (u32 i = 0; i < doc->sym_count; ++i) {
        const YSCRIPT_SYMBOL* s = &doc->syms[i];
        if (s->kind == YSCRIPT_SYM_FUNC && strcmp(s->name, callee) == 0) {
            snprintf(out_sig->signature, sizeof(out_sig->signature), "%s", s->detail);
            snprintf(out_sig->doc, sizeof(out_sig->doc), "Script function (line %u).", s->decl_line);
            out_sig->param_count = s->param_count;
            for (u32 p = 0; p < s->param_count; ++p) {
                snprintf(out_sig->param_labels[p], sizeof(out_sig->param_labels[p]), "%s: %s", s->param_names[p], s->param_types[p]);
            }
            if (out_sig->param_count > 0 && out_sig->active_param >= out_sig->param_count) out_sig->active_param = out_sig->param_count - 1U;
            return true;
        }
    }

    // 2. Built-in / namespace / constructor
    const BUILTIN_META* bm = find_builtin(callee);
    if (bm) {
        build_builtin_sig(bm, out_sig->signature, sizeof(out_sig->signature));
        snprintf(out_sig->doc, sizeof(out_sig->doc), "%s", bm->doc);
        out_sig->param_count = bm->param_count;
        for (u32 p = 0; p < bm->param_count; ++p) {
            snprintf(out_sig->param_labels[p], sizeof(out_sig->param_labels[p]), "%s", bm->params[p]);
        }
        if (out_sig->param_count > 0 && out_sig->active_param >= out_sig->param_count) out_sig->active_param = out_sig->param_count - 1U;
        return true;
    }

    // 3. External API catalog function
    if (api) {
        for (u32 i = 0; i < api->func_count; ++i) {
            const YSCRIPT_API_FUNC* fn = &api->funcs[i];
            if (strcmp(fn->name, callee) == 0) {
                snprintf(out_sig->signature, sizeof(out_sig->signature), "%s", fn->signature);
                snprintf(out_sig->doc, sizeof(out_sig->doc), "%s", fn->doc);
                out_sig->param_count = fn->param_count;
                for (u32 p = 0; p < fn->param_count; ++p) {
                    snprintf(out_sig->param_labels[p], sizeof(out_sig->param_labels[p]), "%s%s%s", fn->param_names[p], fn->param_types[p][0] ? ": " : "", fn->param_types[p]);
                }
                if (out_sig->param_count > 0 && out_sig->active_param >= out_sig->param_count) out_sig->active_param = out_sig->param_count - 1U;
                return true;
            }
        }
    }

    return false;
}
