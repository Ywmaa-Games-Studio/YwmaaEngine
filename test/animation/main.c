// Standalone parallel animation test runner (threaded + -DYMEMORY_NO_THREADS, ReleaseSafe + Debug).

#include "../src/animation/yanim_curve_tests.h"
#include "../src/animation/yanim_graph_tests.h"
#include "../src/animation/yanim_root_motion_tests.h"
#include "../src/resources/animation_tests.h"
#include "../src/test_manager.h"

#include <core/logger.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <memory/scratch_arena.h>

int main(void) {
    MEMORY_SYSTEM_CONFIG mem_cfg = {0};
    if (!memory_system_init(mem_cfg)) {
        PRINT_ERROR("Failed to initialize memory system.");
        return 1;
    }
    yname_system_init();

    test_manager_init();
    animation_register_tests();
    yanim_curve_register_tests();
    yanim_root_motion_register_tests();
    yanim_graph_register_tests();
    u32 failed = test_manager_run_tests();

    scratch_arena_shutdown();
    yname_system_shutdown();
    memory_system_shutdown(0);
    return failed ? 1 : 0;
}
