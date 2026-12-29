#include "version_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/version.h>
#include <core/ymemory.h>
#include <io/filesystem.h>

#include <stdio.h>
#include <string.h>

static u8 runtime_version_matches_macros(void) {
    const YENGINE_VERSION v = yengine_version();
    expect_should_be(YVERSION_MAJOR, v.major);
    expect_should_be(YVERSION_MINOR, v.minor);
    expect_should_be(YVERSION_PATCH, v.patch);
    expect_to_be_true(v.prerelease && strcmp(v.prerelease, YVERSION_PRERELEASE) == 0);
    expect_to_be_true(v.string && strcmp(v.string, YVERSION) == 0);
    expect_to_be_true(strcmp(yengine_version_string(), YVERSION) == 0);
    expect_should_be(YVERSION_PACKED, v.packed);
    expect_should_be(YVERSION_PACK(v.major, v.minor, v.patch), v.packed);
    expect_to_be_true(YVERSION_AT_LEAST(0, 1, 0));
    expect_to_be_true(!YVERSION_AT_LEAST(99, 0, 0));

    YSEMVER parsed = {0};
    expect_to_be_true(ysemver_parse(v.string, &parsed));
    expect_should_be(v.major, parsed.major);
    expect_should_be(v.minor, parsed.minor);
    expect_should_be(v.patch, parsed.patch);
    expect_to_be_true(strcmp(parsed.prerelease, v.prerelease) == 0);
    return true;
}

static u8 semver_parse_format_and_compare(void) {
    YSEMVER a = {0}, b = {0};

    // Valid cases.
    expect_to_be_true(ysemver_parse("0.1.0", &a));
    expect_to_be_true(a.major == 0 && a.minor == 1 && a.patch == 0 && a.prerelease[0] == 0);

    expect_to_be_true(ysemver_parse("1.2.3-alpha.1+build.007", &a));
    expect_to_be_true(a.major == 1 && a.minor == 2 && a.patch == 3 && strcmp(a.prerelease, "alpha.1") == 0);

    char buf[64];
    expect_to_be_true(ysemver_format(&a, buf, sizeof(buf)));
    expect_to_be_true(strcmp(buf, "1.2.3-alpha.1") == 0);
    expect_to_be_false(ysemver_format(&a, buf, 4));
    expect_to_be_false(ysemver_format(0, buf, sizeof(buf)));

    expect_to_be_true(ysemver_parse("2.0.0", &b));
    expect_to_be_true(ysemver_format(&b, buf, sizeof(buf)));
    expect_to_be_true(strcmp(buf, "2.0.0") == 0);

    // Invalid cases.
    expect_to_be_false(ysemver_parse(0, &a));
    expect_to_be_false(ysemver_parse("", &a));
    expect_to_be_false(ysemver_parse("1", &a));
    expect_to_be_false(ysemver_parse("1.2", &a));
    expect_to_be_false(ysemver_parse("1.2.3.4", &a));
    expect_to_be_false(ysemver_parse("01.2.3", &a));
    expect_to_be_false(ysemver_parse("1.02.3", &a));
    expect_to_be_false(ysemver_parse("1.2.03", &a));
    expect_to_be_false(ysemver_parse("1.2.3-", &a));
    expect_to_be_false(ysemver_parse("1.2.3-a..b", &a));
    expect_to_be_false(ysemver_parse("1.2.3-01", &a));
    expect_to_be_false(ysemver_parse("1.2.3+", &a));
    expect_to_be_false(ysemver_parse("1.2.3+a..b", &a));
    expect_to_be_false(ysemver_parse("1.2.3 foo", &a));
    expect_to_be_false(ysemver_parse("99999999999999.0.0", &a));
    expect_to_be_false(ysemver_parse("1.0.0-this-prerelease-string-is-way-too-long", &a));

    // Precedence per SemVer 2.0.0.
    static const char* const ordered[] = {
        "0.0.0",
        "0.1.0-alpha",
        "0.1.0-alpha.1",
        "0.1.0-alpha.beta",
        "0.1.0-beta",
        "0.1.0-beta.2",
        "0.1.0-beta.11",
        "0.1.0-rc.1",
        "0.1.0",
        "0.1.1",
        "0.2.0",
        "1.0.0-alpha",
        "1.0.0",
        "1.0.1",
        "1.1.0",
        "2.0.0",
    };
    const u32 count = (u32)(sizeof(ordered) / sizeof(ordered[0]));
    for (u32 i = 0; i < count; ++i) {
        expect_to_be_true(ysemver_parse(ordered[i], &a));
        expect_should_be(0, ysemver_compare(&a, &a));
        for (u32 j = i + 1; j < count; ++j) {
            expect_to_be_true(ysemver_parse(ordered[j], &b));
            expect_should_be(-1, ysemver_compare(&a, &b));
            expect_should_be(1, ysemver_compare(&b, &a));
        }
    }

    // Build metadata does not affect precedence.
    expect_to_be_true(ysemver_parse("1.0.0+abc", &a));
    expect_to_be_true(ysemver_parse("1.0.0+xyz.1", &b));
    expect_should_be(0, ysemver_compare(&a, &b));
    return true;
}

static u8 compatibility_matrix(void) {
    YSEMVER proj = {0}, eng = {0};

    // Pre-1.0 (0.x.y): same minor is compatible for older patches; different minor is breaking.
    expect_to_be_true(ysemver_parse("0.1.2", &eng));
    expect_to_be_true(ysemver_parse("0.1.2", &proj));
    expect_should_be(YVERSION_COMPAT_EXACT, yengine_version_check_compat(&proj, &eng));

    expect_to_be_true(ysemver_parse("0.1.0", &proj));
    expect_should_be(YVERSION_COMPAT_COMPATIBLE, yengine_version_check_compat(&proj, &eng));

    expect_to_be_true(ysemver_parse("0.0.9", &proj));
    expect_should_be(YVERSION_COMPAT_OLDER_ENGINE, yengine_version_check_compat(&proj, &eng));

    expect_to_be_true(ysemver_parse("0.1.3", &proj));
    expect_should_be(YVERSION_COMPAT_NEWER_ENGINE, yengine_version_check_compat(&proj, &eng));

    expect_to_be_true(ysemver_parse("0.2.0", &proj));
    expect_should_be(YVERSION_COMPAT_NEWER_ENGINE, yengine_version_check_compat(&proj, &eng));

    // Stable (1.x.y+): same major is compatible when project <= engine; different major is breaking.
    expect_to_be_true(ysemver_parse("2.3.0", &eng));
    expect_to_be_true(ysemver_parse("2.3.0", &proj));
    expect_should_be(YVERSION_COMPAT_EXACT, yengine_version_check_compat(&proj, &eng));

    expect_to_be_true(ysemver_parse("2.0.5", &proj));
    expect_should_be(YVERSION_COMPAT_COMPATIBLE, yengine_version_check_compat(&proj, &eng));

    expect_to_be_true(ysemver_parse("1.9.9", &proj));
    expect_should_be(YVERSION_COMPAT_OLDER_ENGINE, yengine_version_check_compat(&proj, &eng));

    expect_to_be_true(ysemver_parse("2.3.1", &proj));
    expect_should_be(YVERSION_COMPAT_NEWER_ENGINE, yengine_version_check_compat(&proj, &eng));

    expect_to_be_true(ysemver_parse("3.0.0", &proj));
    expect_should_be(YVERSION_COMPAT_NEWER_ENGINE, yengine_version_check_compat(&proj, &eng));

    // Unknown/invalid/empty.
    expect_should_be(YVERSION_COMPAT_UNKNOWN, yengine_version_check_project(0));
    expect_should_be(YVERSION_COMPAT_UNKNOWN, yengine_version_check_project(""));
    expect_should_be(YVERSION_COMPAT_UNKNOWN, yengine_version_check_project("not-a-version"));
    expect_should_be(YVERSION_COMPAT_EXACT, yengine_version_check_project(yengine_version_string()));
    return true;
}

static u8 header_fallback_matches_build_zon(void) {
    u64 size = 0;
    char* text = filesystem_read_file("engine/src/core/version.h", &size);
    expect_to_be_true(text != 0 && size > 0);
    const char* marker = "#define YVERSION \"";
    const char* start = strstr(text, marker);
    expect_to_be_true(start != 0);
    start += strlen(marker);
    const char* end = strchr(start, '"');
    expect_to_be_true(end != 0 && end > start);

    char fallback[YVERSION_STRING_MAX] = {0};
    const u64 len = (u64)(end - start);
    expect_to_be_true(len < sizeof(fallback));
    memcpy(fallback, start, (size_t)len);
    fallback[len] = 0;
    yfree(text);

    expect_to_be_true(strcmp(fallback, yengine_version_string()) == 0);
    return true;
}

void version_register_tests(void) {
    test_manager_register_test(runtime_version_matches_macros, "Engine version runtime API matches compile-time macros");
    test_manager_register_test(semver_parse_format_and_compare, "SemVer 2.0 parse, format, and precedence rules");
    test_manager_register_test(compatibility_matrix, "Engine/project version compatibility checks");
    test_manager_register_test(header_fallback_matches_build_zon, "version.h fallback YVERSION matches build.zig.zon");
}
