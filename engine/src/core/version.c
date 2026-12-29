#include "core/version.h"

#include <stdio.h>
#include <string.h>

static b8 is_ascii_digit(char c) {
    return c >= '0' && c <= '9';
}

static b8 is_ident_char(char c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-';
}

static b8 parse_u32_part(const char** cursor, u32* out_value) {
    const char* p = *cursor;
    if (!is_ascii_digit(*p)) return false;
    if (p[0] == '0' && is_ascii_digit(p[1])) return false;  // No leading zeros in SemVer core numbers.
    u64 val = 0;
    while (is_ascii_digit(*p)) {
        val = val * 10u + (u64)(*p - '0');
        if (val > 0xFFFFFFFFu) return false;
        ++p;
    }
    *out_value = (u32)val;
    *cursor = p;
    return true;
}

static b8 is_all_digits(const char* start, u64 len) {
    if (!len) return false;
    for (u64 i = 0; i < len; ++i) {
        if (!is_ascii_digit(start[i])) return false;
    }
    return true;
}

static b8 parse_dot_identifiers(const char** cursor, b8 forbid_leading_zero_numeric, const char** out_start, u64* out_len) {
    const char* p = *cursor;
    const char* start = p;
    for (;;) {
        const char* id_start = p;
        while (is_ident_char(*p)) ++p;
        const u64 id_len = (u64)(p - id_start);
        if (!id_len) return false;
        if (forbid_leading_zero_numeric && id_len > 1 && id_start[0] == '0' && is_all_digits(id_start, id_len)) {
            return false;
        }
        if (*p != '.') break;
        ++p;
    }
    if (out_start) *out_start = start;
    if (out_len) *out_len = (u64)(p - start);
    *cursor = p;
    return true;
}

YENGINE_VERSION yengine_version(void) {
    return (YENGINE_VERSION){
        .major = (u32)YVERSION_MAJOR,
        .minor = (u32)YVERSION_MINOR,
        .patch = (u32)YVERSION_PATCH,
        .prerelease = YVERSION_PRERELEASE,
        .string = YVERSION,
        .packed = YVERSION_PACKED,
    };
}

const char* yengine_version_string(void) {
    return YVERSION;
}

b8 ysemver_parse(const char* text, YSEMVER* out_version) {
    if (!text || !text[0] || !out_version) return false;

    YSEMVER parsed = {0};
    const char* p = text;
    if (!parse_u32_part(&p, &parsed.major) || *p != '.') return false;
    ++p;
    if (!parse_u32_part(&p, &parsed.minor) || *p != '.') return false;
    ++p;
    if (!parse_u32_part(&p, &parsed.patch)) return false;

    if (*p == '-') {
        ++p;
        const char* pre_start = 0;
        u64 pre_len = 0;
        if (!parse_dot_identifiers(&p, true, &pre_start, &pre_len)) return false;
        if (pre_len >= sizeof(parsed.prerelease)) return false;
        memcpy(parsed.prerelease, pre_start, (size_t)pre_len);
        parsed.prerelease[pre_len] = 0;
    }

    if (*p == '+') {
        ++p;
        if (!parse_dot_identifiers(&p, false, 0, 0)) return false;
    }

    if (*p != 0) return false;
    *out_version = parsed;
    return true;
}

b8 ysemver_format(const YSEMVER* version, char* out_buf, u64 out_size) {
    if (!version || !out_buf || !out_size) return false;
    i32 written;
    if (version->prerelease[0]) {
        written = snprintf(out_buf, (size_t)out_size, "%u.%u.%u-%s", version->major, version->minor, version->patch, version->prerelease);
    } else {
        written = snprintf(out_buf, (size_t)out_size, "%u.%u.%u", version->major, version->minor, version->patch);
    }
    return written > 0 && (u64)written < out_size;
}

static i32 compare_prerelease(const char* a, const char* b) {
    const b8 a_empty = !a || !a[0];
    const b8 b_empty = !b || !b[0];
    if (a_empty && b_empty) return 0;
    if (a_empty) return 1;   // Normal release has higher precedence than prerelease.
    if (b_empty) return -1;

    const char* pa = a;
    const char* pb = b;
    for (;;) {
        const char* ea = strchr(pa, '.');
        const char* eb = strchr(pb, '.');
        const u64 la = ea ? (u64)(ea - pa) : (u64)strlen(pa);
        const u64 lb = eb ? (u64)(eb - pb) : (u64)strlen(pb);
        const b8 na = is_all_digits(pa, la);
        const b8 nb = is_all_digits(pb, lb);

        if (na && nb) {
            // Skip any leading zeros if comparing caller-constructed YSEMVER structs.
            const char* sa = pa;
            const char* sb = pb;
            u64 dl_a = la;
            u64 dl_b = lb;
            while (dl_a > 1 && *sa == '0') { ++sa; --dl_a; }
            while (dl_b > 1 && *sb == '0') { ++sb; --dl_b; }
            if (dl_a != dl_b) return dl_a < dl_b ? -1 : 1;
            const int cmp = memcmp(sa, sb, (size_t)dl_a);
            if (cmp != 0) return cmp < 0 ? -1 : 1;
        } else if (na != nb) {
            return na ? -1 : 1;
        } else {
            const u64 min_len = la < lb ? la : lb;
            const int cmp = memcmp(pa, pb, (size_t)min_len);
            if (cmp != 0) return cmp < 0 ? -1 : 1;
            if (la != lb) return la < lb ? -1 : 1;
        }

        if (!ea && !eb) return 0;
        if (!ea) return -1;
        if (!eb) return 1;
        pa = ea + 1;
        pb = eb + 1;
    }
}

i32 ysemver_compare(const YSEMVER* a, const YSEMVER* b) {
    if (!a && !b) return 0;
    if (!a) return -1;
    if (!b) return 1;
    if (a->major != b->major) return a->major < b->major ? -1 : 1;
    if (a->minor != b->minor) return a->minor < b->minor ? -1 : 1;
    if (a->patch != b->patch) return a->patch < b->patch ? -1 : 1;
    return compare_prerelease(a->prerelease, b->prerelease);
}

E_YVERSION_COMPAT yengine_version_check_compat(const YSEMVER* project_ver, const YSEMVER* engine_ver) {
    if (!project_ver || !engine_ver) return YVERSION_COMPAT_UNKNOWN;
    const i32 cmp = ysemver_compare(project_ver, engine_ver);
    if (cmp == 0) return YVERSION_COMPAT_EXACT;
    if (cmp > 0) return YVERSION_COMPAT_NEWER_ENGINE;
    if ((engine_ver->major == 0 && project_ver->major == 0 && project_ver->minor == engine_ver->minor) ||
        (engine_ver->major > 0 && project_ver->major == engine_ver->major)) {
        return YVERSION_COMPAT_COMPATIBLE;
    }
    return YVERSION_COMPAT_OLDER_ENGINE;
}

E_YVERSION_COMPAT yengine_version_check_project(const char* project_engine_version) {
    if (!project_engine_version || !project_engine_version[0]) return YVERSION_COMPAT_UNKNOWN;
    YSEMVER proj = {0};
    if (!ysemver_parse(project_engine_version, &proj)) return YVERSION_COMPAT_UNKNOWN;
    YSEMVER eng = {
        .major = (u32)YVERSION_MAJOR,
        .minor = (u32)YVERSION_MINOR,
        .patch = (u32)YVERSION_PATCH,
    };
    const char* pre = YVERSION_PRERELEASE;
    if (pre && pre[0]) {
        const u64 pre_len = (u64)strlen(pre);
        if (pre_len < sizeof(eng.prerelease)) memcpy(eng.prerelease, pre, (size_t)pre_len + 1);
    }
    return yengine_version_check_compat(&proj, &eng);
}
