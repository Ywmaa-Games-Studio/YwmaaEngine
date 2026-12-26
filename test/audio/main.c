#include "../src/audio/yaudio_tests.h"
#include "../src/test_manager.h"

#include <core/logger.h>
#include <core/ymemory.h>
#include <systems/job_system.h>

int main(void) {
    MEMORY_SYSTEM_CONFIG memory_config = {0};
    if (!memory_system_init(memory_config)) {
        PRINT_ERROR("Failed to initialize memory system.");
        return 1;
    }
    test_manager_init();
    yaudio_register_tests();
    u32 failed = test_manager_run_tests();

    // Again with real workers, so files are read while other threads mix.
    JOB_SYSTEM_CONFIG job_config = {.max_job_thread_count = 4};
    u64 size = 0;
    job_system_init(&size, 0, &job_config);
    void* jobs = yallocate_aligned(size, 64, MEMORY_TAG_JOB);
    if (!jobs || !job_system_init(&size, jobs, &job_config)) return 1;
    failed += test_manager_run_tests();
    job_system_shutdown(jobs);
    yfree(jobs);
    memory_system_shutdown(0);
    return failed ? 1 : 0;
}
