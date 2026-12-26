#pragma once

#include "defines.h"

/**
 * @brief Optional hook for future multithreaded simulation subsystems (ORCA/nav, terrain)
 * to plug into the 1-thread vs N-thread bit-exact determinism test.
 */
typedef u64 (*PFN_DETERMINISM_EXTRA_STAGE)(u32 tick, b8 single_threaded, u32 worker_count, void* user_data);

void threading_determinism_set_extra_hook(PFN_DETERMINISM_EXTRA_STAGE hook, void* user_data);
void threading_determinism_register_tests(void);
