#include "editor_code_look.h"

#ifdef YUI_YWMAA
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>

#define RGBA(hex, alpha) {{{((hex) >> 16 & 255) / 255.0f, ((hex) >> 8 & 255) / 255.0f, ((hex) & 255) / 255.0f, alpha}}}
#define RGB(hex) RGBA(hex, 1.0f)

// The defaults of Godot 4.8's text editor (editor_theme_manager.cpp), with its dark gray theme.
static const EDITOR_CODE_LOOK godot_dark = {
    .background = RGB(0x1A1A1A), .text = RGB(0xCDCFD2), .number = RGBA(0xCDCFD2, 0.5f), .number_active = RGB(0xCDCFD2), .line = RGBA(0xFFFFFF, 0.07f),
    .found = RGBA(0xFFFFFF, 0.14f), .found_active = RGBA(0x70BAFA, 0.45f), .list = RGB(0x1E1E1E), .list_active = RGB(0x3C3C3C),
    .breakpoint = RGB(0xFF7785), .error = RGB(0xFF7785), .warning = RGB(0xE3B333), .executing = RGB(0xFAE345),
    .kinds = {
        [YSCRIPT_HL_COMMENT] = RGBA(0xCDCFD2, 0.5f), [YSCRIPT_HL_KEYWORD] = RGB(0xFF7085), [YSCRIPT_HL_TYPE] = RGB(0x42FFC2), [YSCRIPT_HL_BUILTIN] = RGB(0xA3A3F5),
        [YSCRIPT_HL_FUNCTION] = RGB(0x57B3FF), [YSCRIPT_HL_NUMBER] = RGB(0xA1FFE0), [YSCRIPT_HL_STRING] = RGB(0xFFEDA1), [YSCRIPT_HL_ATTRIBUTE] = RGB(0xFFB373),
        [YSCRIPT_HL_OPERATOR] = RGB(0xABC9FF), [YSCRIPT_HL_ERROR] = RGB(0xFF7785)}};

// Its colors for light themes. Also those of our own light theme.
static const EDITOR_CODE_LOOK godot_light = {
    .background = RGB(0xFFFFFF), .text = RGB(0x1F2328), .number = RGBA(0x1F2328, 0.5f), .number_active = RGB(0x1F2328), .line = RGBA(0x000000, 0.05f),
    .found = RGBA(0x000000, 0.12f), .found_active = RGBA(0x2F7BE0, 0.35f), .list = RGB(0xF7F8FA), .list_active = RGB(0xD6E4FA),
    .breakpoint = RGB(0xD92F3C), .error = RGB(0xC8202E), .warning = RGB(0xA86B00), .executing = RGB(0xC98A00),
    .kinds = {
        [YSCRIPT_HL_COMMENT] = RGBA(0x141414, 0.55f), [YSCRIPT_HL_KEYWORD] = RGB(0xE62282), [YSCRIPT_HL_TYPE] = RGB(0x009933), [YSCRIPT_HL_BUILTIN] = RGB(0x5C2EB8),
        [YSCRIPT_HL_FUNCTION] = RGB(0x0039E6), [YSCRIPT_HL_NUMBER] = RGB(0x008C47), [YSCRIPT_HL_STRING] = RGB(0x996B00), [YSCRIPT_HL_ATTRIBUTE] = RGB(0xCC5E00),
        [YSCRIPT_HL_OPERATOR] = RGB(0x00009C), [YSCRIPT_HL_ERROR] = RGB(0xC8202E)}};

// space_text of Blender 5.3's dark theme (userdef_default_theme.c).
static const EDITOR_CODE_LOOK blender = {
    .background = RGB(0x232323), .gutter = RGB(0x1D1D1D), .text = RGB(0xE6E6E6), .number = RGB(0x777777), .number_active = RGB(0xE6E6E6), .line = RGBA(0xFFFFFF, 0.05f),
    .found = RGBA(0xFFFFFF, 0.14f), .found_active = RGBA(0x71A8FF, 0.45f), .list = RGB(0x181818), .list_active = RGB(0x4772B3),
    .breakpoint = RGB(0xFF4F4F), .error = RGB(0xFF6666), .warning = RGB(0xE6A03A), .executing = RGB(0xFFB13D),
    .kinds = {
        [YSCRIPT_HL_COMMENT] = RGB(0x939393), [YSCRIPT_HL_KEYWORD] = RGB(0xE62E67), [YSCRIPT_HL_TYPE] = RGB(0xC4753B), [YSCRIPT_HL_BUILTIN] = RGB(0xE62E67),
        [YSCRIPT_HL_FUNCTION] = RGB(0x8FC31F), [YSCRIPT_HL_NUMBER] = RGB(0x48D9E6), [YSCRIPT_HL_STRING] = RGB(0xE6D573), [YSCRIPT_HL_ATTRIBUTE] = RGB(0xFF734D),
        [YSCRIPT_HL_ERROR] = RGB(0xFF6666)}};

// Unreal has no text editor: its code is edited in Visual Studio, whose dark colors these are.
static const EDITOR_CODE_LOOK unreal = {
    .background = RGB(0x1A1A1A), .text = RGB(0xDCDCDC), .number = RGB(0x6E7681), .number_active = RGB(0xC6C6C6), .line = RGBA(0xFFFFFF, 0.05f),
    .found = RGBA(0xFFFFFF, 0.14f), .found_active = RGBA(0x0070E0, 0.55f), .list = RGB(0x242424), .list_active = RGB(0x0070E0),
    .breakpoint = RGB(0xE51400), .error = RGB(0xF4645C), .warning = RGB(0xF2B03D), .executing = RGB(0xFFD83B),
    .kinds = {
        [YSCRIPT_HL_COMMENT] = RGB(0x57A64A), [YSCRIPT_HL_KEYWORD] = RGB(0x569CD6), [YSCRIPT_HL_TYPE] = RGB(0x4EC9B0), [YSCRIPT_HL_BUILTIN] = RGB(0xDCDCAA),
        [YSCRIPT_HL_FUNCTION] = RGB(0xDCDCAA), [YSCRIPT_HL_NUMBER] = RGB(0xB5CEA8), [YSCRIPT_HL_STRING] = RGB(0xD69D85), [YSCRIPT_HL_ATTRIBUTE] = RGB(0xBEB7FF),
        [YSCRIPT_HL_OPERATOR] = RGB(0xB4B4B4), [YSCRIPT_HL_ERROR] = RGB(0xF4645C)}};

EDITOR_CODE_LOOK editor_code_look_get(void) {
    const UI_THEME* theme = ui_theme_get();
    if (theme->panel_background.r + theme->panel_background.g + theme->panel_background.b > 1.5f) return godot_light;
    if (theme->corner_radius <= 0.0f) {
        // Cyberpunk: everything in neon, on the color of its fields.
        EDITOR_CODE_LOOK look = godot_dark;
        look.background = theme->input;
        look.background.a = 1.0f;
        look.text = theme->text;
        look.number = theme->text_muted;
        look.number_active = theme->accent;
        look.list = theme->panel_background;
        look.list.a = 1.0f;
        look.list_active = (Color){{{theme->accent.r * 0.4f, theme->accent.g * 0.4f, theme->accent.b * 0.4f, 1.0f}}};
        look.kinds[YSCRIPT_HL_COMMENT] = theme->text_muted;
        look.kinds[YSCRIPT_HL_KEYWORD] = (Color)RGB(0xFF2A6D);
        look.kinds[YSCRIPT_HL_TYPE] = (Color)RGB(0x05D9E8);
        look.kinds[YSCRIPT_HL_BUILTIN] = (Color)RGB(0xC77DFF);
        look.kinds[YSCRIPT_HL_FUNCTION] = (Color)RGB(0x4CC9F0);
        look.kinds[YSCRIPT_HL_NUMBER] = (Color)RGB(0x39FF88);
        look.kinds[YSCRIPT_HL_STRING] = (Color)RGB(0xFCEE0A);
        look.kinds[YSCRIPT_HL_ATTRIBUTE] = (Color)RGB(0xFF9F1C);
        return look;
    }
    switch (theme->graph_style) {
        case UI_GRAPH_STYLE_GODOT: return godot_dark;
        case UI_GRAPH_STYLE_UNREAL: return unreal;
        default: return blender;
    }
}

Color editor_code_control_color(const EDITOR_CODE_LOOK* look) {
    const Color keyword = look->kinds[YSCRIPT_HL_KEYWORD];
    if (keyword.r == godot_dark.kinds[YSCRIPT_HL_KEYWORD].r && keyword.g == godot_dark.kinds[YSCRIPT_HL_KEYWORD].g) return (Color)RGB(0xFF8CCC);
    if (keyword.r == godot_light.kinds[YSCRIPT_HL_KEYWORD].r && keyword.g == godot_light.kinds[YSCRIPT_HL_KEYWORD].g) return (Color)RGB(0xBD1FCC);
    if (keyword.r == unreal.kinds[YSCRIPT_HL_KEYWORD].r && keyword.g == unreal.kinds[YSCRIPT_HL_KEYWORD].g) return (Color)RGB(0xD8A0DF);
    return keyword;
}

const char* editor_code_symbol_icon(E_YSCRIPT_SYMBOL_KIND kind) {
    switch (kind) {
        case YSCRIPT_SYM_FUNC:
        case YSCRIPT_SYM_BUILTIN: return UI_ICON_SQUARE_FUNCTION;
        case YSCRIPT_SYM_GLOBAL_CONST:
        case YSCRIPT_SYM_LOCAL_CONST: return UI_ICON_HASH;
        case YSCRIPT_SYM_TYPE: return UI_ICON_TYPE;
        case YSCRIPT_SYM_NAMESPACE: return UI_ICON_BRACES;
        case YSCRIPT_SYM_COMPONENT: return UI_ICON_COMPONENT;
        case YSCRIPT_SYM_PROPERTY: return UI_ICON_WRENCH;
        case YSCRIPT_SYM_ATTRIBUTE: return UI_ICON_AT_SIGN;
        case YSCRIPT_SYM_KEYWORD: return UI_ICON_KEY_ROUND;
        default: return UI_ICON_VARIABLE;
    }
}

Color editor_code_symbol_color(const EDITOR_CODE_LOOK* look, E_YSCRIPT_SYMBOL_KIND kind) {
    u32 as = YSCRIPT_HL_PLAIN;
    switch (kind) {
        case YSCRIPT_SYM_FUNC: as = YSCRIPT_HL_FUNCTION; break;
        case YSCRIPT_SYM_BUILTIN: as = YSCRIPT_HL_BUILTIN; break;
        case YSCRIPT_SYM_TYPE:
        case YSCRIPT_SYM_NAMESPACE:
        case YSCRIPT_SYM_COMPONENT: as = YSCRIPT_HL_TYPE; break;
        case YSCRIPT_SYM_ATTRIBUTE: as = YSCRIPT_HL_ATTRIBUTE; break;
        case YSCRIPT_SYM_KEYWORD: as = YSCRIPT_HL_KEYWORD; break;
        case YSCRIPT_SYM_GLOBAL_CONST:
        case YSCRIPT_SYM_LOCAL_CONST: as = YSCRIPT_HL_NUMBER; break;
        default: break;
    }
    return look->kinds[as].a > 0.0f ? look->kinds[as] : look->text;
}

#endif  // YUI_YWMAA
