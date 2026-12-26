#pragma once
// For the engine: what filesystem_read_async needs from its loop.

#include "defines.h"

/** @brief Sends the events of what was read. In each round of the engine's loop. */
YAPI void file_reads_update(void);
/** @brief Nothing writes into a program's memory any more afterwards. Doesn't wait for a disk. */
YAPI void file_reads_stop(void);
