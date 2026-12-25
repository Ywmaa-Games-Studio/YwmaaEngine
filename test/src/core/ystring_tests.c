#include "ystring_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <core/ystring.h>
#include <string.h>

static u8 strings_append_to_themselves(void) {
    char text[64] = "part";
    string_append_int(text, text, 12);
    string_append_char(text, text, '/');
    string_append_string(text, text, "file ");
    string_append_bool(text, text, true);
    expect_to_be_true(strcmp(text, "part12/file true") == 0);

    char other[64];
    string_append_string(other, text, "!");
    expect_to_be_true(strcmp(other, "part12/file true!") == 0);
    expect_to_be_true(strcmp(text, "part12/file true") == 0);
    return true;
}

void ystring_register_tests(void) {
    test_manager_register_test(strings_append_to_themselves, "Strings can be appended to themselves");
}
