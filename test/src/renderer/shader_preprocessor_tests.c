#include "shader_preprocessor_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <core/ystring.h>
#include <defines.h>
#include <renderer/shader_preprocessor.h>

static b8 preprocess(char* text, const char* name) {
    return shader_preprocess(text, string_length(text), name);
}

static u8 test_shader_preprocessor_selects_branch(void) {
    char vulkan[] = "a\n#ifdef VULKAN\nb\n#else\nc\n#endif\nd";
    char webgpu[] = "a\n#ifdef VULKAN\nb\n#else\nc\n#endif\nd";
    expect_to_be_true(preprocess(vulkan, "VULKAN"));
    expect_to_be_true(preprocess(webgpu, "WEBGPU"));
    // Lines are blanked, not removed, so line numbers stay the same.
    expect_to_be_true(strings_equal(vulkan, "a\n             \nb\n     \n \n      \nd"));
    expect_to_be_true(strings_equal(webgpu, "a\n             \n \n     \nc\n      \nd"));

    // Nested: an inactive parent keeps both inner branches off. Names match as whole words.
    char nested[] = "#ifdef VULKAN\n#ifdef WEBGPU\na\n#else\nb\n#endif\n#endif\n#ifdef VULKAN2\nc\n#endif\nd";
    expect_to_be_true(preprocess(nested, "WEBGPU"));
    expect_to_be_true(string_index_of(nested, 'a') == -1);
    expect_to_be_true(string_index_of(nested, 'b') == -1);
    expect_to_be_true(string_index_of(nested, 'c') == -1);
    expect_to_be_true(string_index_of(nested, 'd') != -1);

    // Several names can be defined at once.
    char several[] = "#ifdef MDI\na\n#endif\n#ifdef VULKAN // comment\nb\n#endif\n#ifdef VUL\nc\n#endif";
    char empty[] = "#ifdef VULKAN\na\n#endif";
    expect_to_be_true(preprocess(several, "VULKAN MDI"));
    expect_to_be_true(string_index_of(several, 'a') != -1);
    expect_to_be_true(string_index_of(several, 'b') != -1);
    expect_to_be_true(string_index_of(several, 'c') == -1);
    expect_to_be_true(preprocess(empty, ""));
    expect_to_be_true(string_index_of(empty, 'a') == -1);
    return true;
}

// A shader's own names count from their line on, unless they are in a part that is off.
static u8 test_shader_preprocessor_own_names(void) {
    char text[] = "#ifdef MOVES\na\n#endif\n#define MOVES\n#ifdef MOVES\nb\n#ifdef MDI\n#define HOLES // why\n#endif\n#endif\n#ifdef HOLES\nc\n#endif\n#ifdef MDI\nd\n#endif";
    char multi_draw[sizeof(text)];
    string_ncopy(multi_draw, text, sizeof(text));
    expect_to_be_true(preprocess(text, "VULKAN"));
    expect_to_be_true(string_index_of(text, 'a') == -1 && string_index_of(text, 'b') != -1);
    expect_to_be_true(string_index_of(text, 'c') == -1 && string_index_of(text, 'd') == -1);
    expect_to_be_true(string_index_of(text, '#') == -1);
    expect_to_be_true(preprocess(multi_draw, "VULKAN MDI"));
    expect_to_be_true(string_index_of(multi_draw, 'c') != -1 && string_index_of(multi_draw, 'd') != -1);
    return true;
}

static u8 test_shader_preprocessor_rejects_errors(void) {
    char unclosed[] = "#ifdef VULKAN\na";
    char stray_else[] = "#else\na";
    char stray_endif[] = "a\n#endif";
    char double_else[] = "#ifdef VULKAN\n#else\n#else\n#endif";
    char value[] = "#define A 1\n";
    char nameless[] = "#define\n";
    char unknown[] = "#if A\n#endif\n";
    expect_to_be_false(preprocess(value, "VULKAN"));
    expect_to_be_false(preprocess(nameless, "VULKAN"));
    expect_to_be_false(preprocess(unclosed, "VULKAN"));
    expect_to_be_false(preprocess(stray_else, "VULKAN"));
    expect_to_be_false(preprocess(stray_endif, "VULKAN"));
    expect_to_be_false(preprocess(double_else, "VULKAN"));
    expect_to_be_false(preprocess(unknown, "VULKAN"));
    return true;
}

void shader_preprocessor_register_tests(void) {
    test_manager_register_test(test_shader_preprocessor_selects_branch, "Shader preprocessor: #ifdef/#else pick the renderer's branch and keep line numbers");
    test_manager_register_test(test_shader_preprocessor_own_names, "Shader preprocessor: a shader's own #define counts from its line on");
    test_manager_register_test(test_shader_preprocessor_rejects_errors, "Shader preprocessor: unbalanced or unknown directives fail");
}
