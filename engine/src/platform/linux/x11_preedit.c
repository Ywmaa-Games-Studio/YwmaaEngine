#include "x11_preedit.h"

#include <string.h>

static b8 is_character_start(char byte) {
    return ((u8)byte & 0xC0) != 0x80;
}

u32 x11_preedit_offset(const X11_PREEDIT* preedit, u32 character) {
    u32 i = 0;
    while (i < preedit->length && character) {
        do {
            ++i;
        } while (i < preedit->length && !is_character_start(preedit->text[i]));
        --character;
    }
    return i;
}

void x11_preedit_replace(X11_PREEDIT* preedit, u32 first, u32 count, const char* text) {
    const u32 start = x11_preedit_offset(preedit, first);
    u32 end = start;
    while (end < preedit->length && count) {
        do {
            ++end;
        } while (end < preedit->length && !is_character_start(preedit->text[end]));
        --count;
    }
    const u32 rest = preedit->length - end;
    const u32 room = X11_PREEDIT_MAX - start - rest;
    u32 added = text ? (u32)strlen(text) : 0;
    if (added > room) {
        added = room;
        while (added && !is_character_start(text[added])) --added;
    }
    memmove(preedit->text + start + added, preedit->text + end, rest);
    if (added) memcpy(preedit->text + start, text, added);
    preedit->length = start + added + rest;
    preedit->text[preedit->length] = 0;
}
