#include "../src/audio/yaudio_tests.h"
#include "../src/test_manager.h"

#include <core/logger.h>
#include <core/ymemory.h>

int main(void) {
    MEMORY_SYSTEM_CONFIG memory_config = {0};
    if (!memory_system_init(memory_config)) {
        PRINT_ERROR("Failed to initialize memory system.");
        return 1;
    }
    test_manager_init();
    yaudio_register_tests();
    const u32 failed = test_manager_run_tests();
    memory_system_shutdown(0);
    return failed ? 1 : 0;
}
