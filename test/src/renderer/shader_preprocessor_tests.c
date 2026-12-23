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

static u8 test_shader_preprocessor_rejects_errors(void) {
    char unclosed[] = "#ifdef VULKAN\na";
    char stray_else[] = "#else\na";
    char stray_endif[] = "a\n#endif";
    char double_else[] = "#ifdef VULKAN\n#else\n#else\n#endif";
    char unknown[] = "#define A 1\n";
    expect_to_be_false(preprocess(unclosed, "VULKAN"));
    expect_to_be_false(preprocess(stray_else, "VULKAN"));
    expect_to_be_false(preprocess(stray_endif, "VULKAN"));
    expect_to_be_false(preprocess(double_else, "VULKAN"));
    expect_to_be_false(preprocess(unknown, "VULKAN"));
    return true;
}

void shader_preprocessor_register_tests(void) {
    test_manager_register_test(test_shader_preprocessor_selects_branch, "Shader preprocessor: #ifdef/#else pick the renderer's branch and keep line numbers");
    test_manager_register_test(test_shader_preprocessor_rejects_errors, "Shader preprocessor: unbalanced or unknown directives fail");
}
