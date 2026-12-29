#pragma once

#include "defines.h"

#ifdef YVERSION_HAS_BUILD_HEADER
#include "yversion_build.h"
#endif

#ifndef YVERSION_MAJOR
// Fallback for out-of-tree C/Zig builds that only add engine/src as an include path.
// Keep in sync with build.zig.zon (verified by version_tests).
#define YVERSION_MAJOR 0
#define YVERSION_MINOR 1
#define YVERSION_PATCH 0
#define YVERSION_PRERELEASE ""
#define YVERSION "0.1.0"
#endif

/** @brief Packs major/minor/patch into a 32-bit sortable integer (10/10/12 bits, matching VK_MAKE_API_VERSION variant 0). */
#define YVERSION_PACK(major, minor, patch) ((((u32)(major) & 0x3FFu) << 22) | (((u32)(minor) & 0x3FFu) << 12) | ((u32)(patch) & 0xFFFu))

/** @brief Packed integer representation of the current engine version. */
#define YVERSION_PACKED YVERSION_PACK(YVERSION_MAJOR, YVERSION_MINOR, YVERSION_PATCH)

/** @brief True when the compiled engine version is at least major.minor.patch. */
#define YVERSION_AT_LEAST(major, minor, patch) (YVERSION_PACKED >= YVERSION_PACK((major), (minor), (patch)))

/** @brief Maximum buffer size (including NUL terminator) for a formatted engine version string. */
#define YVERSION_STRING_MAX 64

/** @brief Runtime description of the running Ywmaa Engine version. */
typedef struct YENGINE_VERSION {
    u32 major;
    u32 minor;
    u32 patch;
    const char* prerelease;
    const char* string;
    u32 packed;
} YENGINE_VERSION;

/** @brief Parsed Semantic Versioning 2.0.0 version (build metadata ignored for precedence). */
typedef struct YSEMVER {
    u32 major;
    u32 minor;
    u32 patch;
    char prerelease[32];
} YSEMVER;

/** @brief Compatibility relation between a project's recorded engine version and the running engine. */
typedef enum E_YVERSION_COMPAT {
    YVERSION_COMPAT_EXACT = 0,
    YVERSION_COMPAT_COMPATIBLE,
    YVERSION_COMPAT_OLDER_ENGINE,
    YVERSION_COMPAT_NEWER_ENGINE,
    YVERSION_COMPAT_UNKNOWN
} E_YVERSION_COMPAT;

/** @brief Returns the version metadata of the running engine. */
YAPI YENGINE_VERSION yengine_version(void);

/** @brief Returns the SemVer string of the running engine (e.g. "0.1.0"). */
YAPI const char* yengine_version_string(void);

/** @brief Strictly parses a SemVer 2.0.0 string into out_version. Returns false on invalid input. */
YAPI b8 ysemver_parse(const char* text, YSEMVER* out_version);

/** @brief Formats a YSEMVER into out_buf as "MAJOR.MINOR.PATCH" or "MAJOR.MINOR.PATCH-PRERELEASE". */
YAPI b8 ysemver_format(const YSEMVER* version, char* out_buf, u64 out_size);

/** @brief Compares two SemVer values per SemVer 2.0.0 precedence rules (-1, 0, or 1). */
YAPI i32 ysemver_compare(const YSEMVER* a, const YSEMVER* b);

/** @brief Evaluates compatibility of project_ver when opened with engine_ver. */
YAPI E_YVERSION_COMPAT yengine_version_check_compat(const YSEMVER* project_ver, const YSEMVER* engine_ver);

/** @brief Parses project_engine_version and evaluates compatibility against the running engine. */
YAPI E_YVERSION_COMPAT yengine_version_check_project(const char* project_engine_version);
