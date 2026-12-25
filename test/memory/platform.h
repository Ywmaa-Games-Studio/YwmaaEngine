#pragma once

#include "defines.h"

extern u32 platform_blocks;    // given out by platform_allocate and not freed
extern b8 platform_refuses;    // then there is no more memory
extern u32 logged_errors;
extern b8 log_errors;          // whether they are printed as well
