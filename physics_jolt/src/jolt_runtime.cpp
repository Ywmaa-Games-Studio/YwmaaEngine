#include "jolt_runtime.h"

#include <Jolt/Core/Factory.h>
#include <Jolt/RegisterTypes.h>

#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <thread>

extern "C" {
#include "core/logger.h"
}

// --- Memory ---

static void* memory_allocate(size_t size) {
    return yallocate(size, MEMORY_TAG_PHYSICS);
}

static void* memory_reallocate(void* block, size_t old_size, size_t new_size) {
    if (!block) return yallocate(new_size, MEMORY_TAG_PHYSICS);
    return yreallocate(block, old_size, new_size, MEMORY_TAG_PHYSICS);
}

static void memory_free(void* block) {
    if (block) yfree(block);
}

static void* memory_allocate_aligned(size_t size, size_t alignment) {
    return yallocate_aligned(size, (u16)alignment, MEMORY_TAG_PHYSICS);
}

// --- Shared tables ---

static std::mutex runtime_mutex;
static u32 runtime_user_count = 0;

static void trace(const char* format, ...) {
    char text[512];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(text, sizeof(text), format, arguments);
    va_end(arguments);
    PRINT_WARNING("Jolt: %s", text);
}

#ifdef JPH_ENABLE_ASSERTS
static bool assert_failed(const char* expression, const char* message, const char* file, JPH::uint line) {
    PRINT_ERROR("Jolt: %s:%u: (%s) %s", file, line, expression, message ? message : "");
    return true;  // stop in the debugger
}
#endif

bool jolt_runtime_acquire() {
    std::lock_guard<std::mutex> lock(runtime_mutex);
    if (runtime_user_count++) return true;
    JPH::Allocate = memory_allocate;
    JPH::Reallocate = memory_reallocate;
    JPH::Free = memory_free;
    JPH::AlignedAllocate = memory_allocate_aligned;
    JPH::AlignedFree = memory_free;
    JPH::Trace = trace;
#ifdef JPH_ENABLE_ASSERTS
    JPH::AssertFailed = assert_failed;
#endif
    if (!JPH::VerifyJoltVersionID()) {
        PRINT_ERROR("Jolt was built with other flags than physics_jolt.");
        --runtime_user_count;
        return false;
    }
    JPH::Factory::sInstance = new JPH::Factory();
    JPH::RegisterTypes();
    return true;
}

void jolt_runtime_release() {
    std::lock_guard<std::mutex> lock(runtime_mutex);
    if (--runtime_user_count) return;
    JPH::UnregisterTypes();
    delete JPH::Factory::sInstance;
    JPH::Factory::sInstance = nullptr;
}

// --- Scratch space ---

// Everything has a multiple of this size, so there are no gaps to remember.
static constexpr u64 scratch_alignment = JPH_RVECTOR_ALIGNMENT;

YTempAllocator::YTempAllocator(u64 size) {
    size = JPH::AlignUp(size, scratch_alignment);
    void* block = yallocate_aligned(size, (u16)scratch_alignment, MEMORY_TAG_PHYSICS);
    if (block) linear_allocator_create(size, block, &mArena);
}

YTempAllocator::~YTempAllocator() {
    void* block = mArena.memory;
    linear_allocator_destroy(&mArena);
    if (block) yfree(block);
}

void* YTempAllocator::Allocate(JPH::uint inSize) {
    if (!inSize) return nullptr;
    const u64 size = JPH::AlignUp((u64)inSize, scratch_alignment);
    if (mArena.allocated + size > mArena.total_size) {
        ++mOverflowCount;
        return yallocate_aligned(size, (u16)scratch_alignment, MEMORY_TAG_PHYSICS);
    }
    void* block = linear_allocator_allocate_aligned(&mArena, size, scratch_alignment);
    if (mArena.allocated > mPeak) mPeak = mArena.allocated;
    return block;
}

void YTempAllocator::Free(void* inAddress, JPH::uint inSize) {
    if (!inAddress) return;
    const u8* start = (const u8*)mArena.memory;
    const u8* address = (const u8*)inAddress;
    if (address < start || address >= start + mArena.total_size) {
        yfree(inAddress);
        return;
    }
    LINEAR_ALLOCATOR_MARKER marker = {};
    marker.allocated = (u64)(address - start);
    JPH_ASSERT(marker.allocated + JPH::AlignUp((u64)inSize, scratch_alignment) == mArena.allocated, "Freed in the wrong order");
    linear_allocator_rewind(&mArena, marker);
}

// --- Jobs ---

YJobSystem::YJobSystem() : JobSystemWithBarrier(1) {
    // The second page is only allocated if helpers still hold jobs of the step before.
    mJobs.Init(2 * JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsJobs);
    job_counter_init(&mHelpers);
}

YJobSystem::~YJobSystem() {
    // Helpers that didn't get their turn yet still point to this.
    job_counter_wait(&mHelpers);
}

void YJobSystem::Clear() {
    while (Job* job = Pop()) job->Release();
}

int YJobSystem::GetMaxConcurrency() const {
    return (int)job_system_worker_count() + 1;
}

YJobSystem::Job* YJobSystem::AllocateJob(const char* inName, JPH::ColorArg inColor, const JobFunction& inJobFunction, JPH::uint32 inNumDependencies) {
    for (;;) {
        const JPH::uint32 index = mJobs.ConstructObject(inName, inColor, this, inJobFunction, inNumDependencies);
        if (index != AvailableJobs::cInvalidObjectIndex) return &mJobs.Get(index);
        JPH_ASSERT(false, "No jobs available");
        std::this_thread::yield();
    }
}

JPH::JobHandle YJobSystem::CreateJob(const char* inName, JPH::ColorArg inColor, const JobFunction& inJobFunction, JPH::uint32 inNumDependencies) {
    Job* job = AllocateJob(inName, inColor, inJobFunction, inNumDependencies);
    JobHandle handle(job);  // keeps it, as it may be done before this returns
    if (!inNumDependencies) QueueJob(job);
    return handle;
}

void YJobSystem::CreateJobs(const char* inName, JPH::ColorArg inColor, const JobFunction& inJobFunction, JobHandle* outJobs, JPH::uint32 inNumJobs, JPH::uint32 inNumDependencies) {
    for (JPH::uint32 i = 0; i < inNumJobs; ++i) outJobs[i] = JobHandle(AllocateJob(inName, inColor, inJobFunction, inNumDependencies));
    if (!inNumDependencies) {
        static_assert(sizeof(JobHandle) == sizeof(Job*), "Jolt does the same");
        QueueJobs(reinterpret_cast<Job**>(outJobs), inNumJobs);
    }
}

JPH::JobSystem::Job* YJobSystem::Pop() {
    if (!mQueueCount.load(std::memory_order_relaxed)) return nullptr;
    std::lock_guard<JPH::Mutex> lock(mQueueMutex);
    const JPH::uint32 count = mQueueCount.load(std::memory_order_relaxed);
    if (!count) return nullptr;
    Job* job = mQueue[mQueueStart];
    mQueueStart = (mQueueStart + 1) & (cQueueSize - 1);
    mQueueCount.store(count - 1, std::memory_order_relaxed);
    return job;
}

// Whether this thread is adding a helper right now.
static thread_local bool is_calling_helpers = false;

void YJobSystem::Help() {
    // The engine's queues were full, so it runs the helper at once, in the middle of a job. The stepping thread does all
    // jobs that nobody else does, so this one isn't needed.
    if (!is_calling_helpers) {
        while (Job* job = Pop()) {
            job->Execute();  // does nothing if the stepping thread was faster
            job->Release();
        }
    }
    mHelperCount.fetch_sub(1, std::memory_order_relaxed);
}

void YJobSystem::RunHelper(void* context, u32 worker_index) {
    (void)worker_index;
    static_cast<YJobSystem*>(context)->Help();
}

void YJobSystem::CallHelpers(u32 job_count) {
    const u32 max_count = job_system_worker_count();
    u32 count = mHelperCount.load(std::memory_order_relaxed);
    while (job_count && count < max_count) {
        if (!mHelperCount.compare_exchange_weak(count, count + 1, std::memory_order_relaxed)) continue;
        is_calling_helpers = true;
        job_dispatch(RunHelper, this, &mHelpers, YJOB_OWNER_NONE);
        is_calling_helpers = false;
        --job_count;
        ++count;
    }
}

void YJobSystem::QueueJob(Job* inJob) {
    QueueJobs(&inJob, 1);
}

void YJobSystem::QueueJobs(Job** inJobs, JPH::uint inNumJobs) {
    {
        std::lock_guard<JPH::Mutex> lock(mQueueMutex);
        JPH::uint32 count = mQueueCount.load(std::memory_order_relaxed);
        for (JPH::uint i = 0; i < inNumJobs && count < cQueueSize; ++i) {
            inJobs[i]->AddRef();
            mQueue[(mQueueStart + count++) & (cQueueSize - 1)] = inJobs[i];
        }
        mQueueCount.store(count, std::memory_order_relaxed);
    }
    CallHelpers(inNumJobs);
}

void YJobSystem::FreeJob(Job* inJob) {
    mJobs.DestructObject(inJob);
}
