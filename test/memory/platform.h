#pragma once

#include "defines.h"

extern _Atomic u32 platform_blocks;      // given out by platform_allocate and not freed
extern _Atomic u32 platform_alloc_calls; // total calls to platform_allocate
extern i32 platform_fail_after;  // -1 disabled; >= 0 allows N allocations then refuses
extern b8 platform_refuses;      // then there is no more memory
extern _Atomic u32 mutex_creates;        // total calls to ymutex_create
extern u32 logged_errors;
extern u32 logged_warnings;
extern b8 log_errors;            // whether they are printed as well
extern b8 capture_logs;          // when true, appends ERROR/WARNING messages to log_capture_buf
extern char log_capture_buf[8192];
extern u32 log_capture_len;
void log_capture_reset(void);
