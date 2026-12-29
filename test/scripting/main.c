#include "../src/scripting/scripting_tests.h"
#include "../src/test_manager.h"

#include <core/logger.h>
#include <core/ymemory.h>
#include <core/yname.h>

int main(void) {
    MEMORY_SYSTEM_CONFIG memory_config = {0};
    if (!memory_system_init(memory_config)) {
        PRINT_ERROR("Failed to initialize memory system.");
        return 1;
    }
    if (!yname_system_init()) {
        PRINT_ERROR("Failed to initialize yname system.");
        memory_system_shutdown(0);
        return 1;
    }

    test_manager_init();
    scripting_register_tests();
    u32 failed = test_manager_run_tests();

    yname_system_shutdown();
    memory_system_shutdown(0);
    return failed ? 1 : 0;
}

