// The UI's unit tests with the UI's own library instead of the engine: part of `zig build test`.
// The tests are the ones in test/src/ui. Not here: ui_host_tests.c and ui_gui_tests.c, and the parts of
// ui_nav_tests.c with a gamepad, because they test the engine's side; and ui_browser_page_tests.c, because
// two test programs would write the same page at the same time.

#include "test_manager.h"
#include "core/language_tests.h"
#include "ui/ui_access_tests.h"
#include "ui/ui_html_tests.h"
#include "ui/ui_inspector_tests.h"
#include "ui/ui_language_tests.h"
#include "ui/ui_layout_tests.h"
#include "ui/ui_nav_tests.h"
#include "ui/ui_text_edit_tests.h"
#include "ui/ui_text_layout_tests.h"
#include "ui/ui_text_tests.h"
#include "ui/ui_theme_tests.h"
#include "ui/ui_widget_tests.h"

#include <core/logger.h>
#include <stdio.h>

#define MAX_TESTS 512

// The engine's test_manager.c needs the engine.
static struct {
    PFN_test run;
    const char* description;
} tests[MAX_TESTS];
static u32 test_count;
static u32 tests_lost;

void test_manager_register_test(PFN_test run, char* description) {
    if (test_count == MAX_TESTS) {
        tests_lost++;
        return;
    }
    tests[test_count].run = run;
    tests[test_count++].description = description;
}

int main(void) {
    ui_layout_register_tests();
    ui_text_layout_register_tests();
    ui_text_register_tests();
    ui_html_register_tests();
    ui_text_edit_register_tests();
    ui_widget_register_tests();
    ui_theme_register_tests();
    ui_inspector_register_tests();
    ui_access_register_tests();
    ui_nav_register_tests();
    language_register_tests();
    ui_language_register_tests();

    u32 failed = 0, skipped = 0;
    for (u32 i = 0; i < test_count; ++i) {
        u8 result = tests[i].run();
        if (result == true) continue;
        if (result == BYPASS) {
            skipped++;
            continue;
        }
        failed++;
        PRINT_ERROR("[FAILED]: %s", tests[i].description);
    }
    if (tests_lost) PRINT_ERROR("%u tests didn't fit, raise MAX_TESTS.", tests_lost);
    printf("UI without the engine: %u passed, %u failed, %u skipped.\n", test_count - failed - skipped, failed, skipped);
    return failed || tests_lost ? 1 : 0;
}
