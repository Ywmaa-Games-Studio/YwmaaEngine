// Standalone render_extract & Render Thread test runner (threaded + -DYMEMORY_NO_THREADS, ReleaseSafe + Debug).

#include "../src/renderer/render_extract_tests.h"
#include "../src/test_manager.h"

#include <core/logger.h>
#include <core/ymemory.h>

int main(void) {
    MEMORY_SYSTEM_CONFIG mem_cfg = {0};
    if (!memory_system_init(mem_cfg)) {
        PRINT_ERROR("Failed to initialize memory system.");
        return 1;
    }

    test_manager_init();
    render_extract_register_tests();
    u32 failed = test_manager_run_tests();

    memory_system_shutdown(0);
    return failed ? 1 : 0;
}
