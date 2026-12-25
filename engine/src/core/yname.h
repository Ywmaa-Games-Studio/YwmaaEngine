#pragma once

#include "defines.h"

/**
 * @brief A name as a number, for names that are compared often: nodes, bones, parts of an asset, shader parameters.
 *
 * It is a hash of the text, so the same text has the same number on every thread, in every run and on every platform.
 * Upper and lower case differ. The text is kept, and can be asked for with yname_string.
 * Assets are referred to by ASSET_ID (core/uuid.h), which stays the same when they are renamed.
 */
typedef u64 yname;

// The name of no text and of the empty text.
#define YNAME_NONE 0

/** @brief Starts the table of texts. The engine does this right after the memory system. */
YAPI b8 yname_system_init(void);
YAPI void yname_system_shutdown(void);

/**
 * @brief The name for a text, which is kept if it is new. Only new texts can allocate.
 * @returns YNAME_NONE for no or empty text, and with an error in the log if another text has the same number.
 */
YAPI yname yname_create(const char* text);

/** @brief The number that yname_create gives a text, without keeping the text or taking a lock. */
YAPI yname yname_hash(const char* text);

/** @brief The text of a name, "" if it isn't known. It stays valid until the engine shuts down. */
YAPI const char* yname_string(yname name);
