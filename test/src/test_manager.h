
#pragma once

#include <defines.h>

#define BYPASS 2

typedef u8 (*PFN_test)(void);

void test_manager_init(void);

// Before the groups are registered. "--part=2/4" keeps only every fourth of them, from the second one on, so that several
// processes can share the work. False, and nothing happens, if the argument is another one.
b8 test_manager_part_set(const char* argument);

// The variable YTEST_ONLY of the environment keeps only those with this text in their description.
void test_manager_register_test(PFN_test, char* desc);

// Registers what a function registers, together. See test_manager_part_set.
void test_manager_group(void (*register_tests)(void));

// Returns the number of failed tests.
u32 test_manager_run_tests(void);