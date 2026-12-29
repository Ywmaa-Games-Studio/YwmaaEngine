#pragma once
// Jolt on top of the engine: its memory, its scratch space for steps, and its jobs. Include Jolt/Jolt.h first.

#include <Jolt/Jolt.h>

#include <Jolt/Core/FixedSizeFreeList.h>
#include <Jolt/Core/JobSystemWithBarrier.h>
#include <Jolt/Core/Mutex.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/PhysicsSettings.h>

// Jolt's headers come first, as defines.h makes macros of true and false.
extern "C" {
#include "core/ymemory.h"
#include "memory/linear_allocator.h"
}
#include "systems/job_system.h"

// Jolt has tables that all worlds share: the first world makes them, the last one frees them.
bool jolt_runtime_acquire();
void jolt_runtime_release();

// Scratch space in one block that is allocated with the world. Jolt frees in the opposite order.
// If the block is too small, the rest comes from the engine's heap instead of ending the program.
class YTempAllocator final : public JPH::TempAllocator {
public:
    explicit YTempAllocator(u64 size);
    ~YTempAllocator() override;
    bool IsValid() const { return mArena.memory != nullptr; }

    void* Allocate(JPH::uint inSize) override;
    void Free(void* inAddress, JPH::uint inSize) override;

    u64 GetSize() const { return mArena.total_size; }
    u64 GetAllocated() const { return mArena.allocated; }
    u64 GetPeak() const { return mPeak; }
    u32 GetOverflowCount() const { return mOverflowCount; }

private:
    LINEAR_ALLOCATOR mArena = {};
    u64 mPeak = 0;
    u32 mOverflowCount = 0;
};

// Jolt's jobs in the engine's Frame-Compute pool. They wait in a queue of their world. The pool only gets helpers that
// empty it, at most one per worker, so that hundreds of worlds don't fill the engine's queues.
//
// The thread that steps the world works on them, too, and never needs another one to become free: worlds can also be
// stepped from within jobs.
class YJobSystem final : public JPH::JobSystemWithBarrier {
public:
    YJobSystem();
    ~YJobSystem() override;

    // After each step, on its thread: forgets the jobs that it did itself.
    void Clear();

    int GetMaxConcurrency() const override;
    JobHandle CreateJob(const char* inName, JPH::ColorArg inColor, const JobFunction& inJobFunction, JPH::uint32 inNumDependencies) override;
    void CreateJobs(const char* inName, JPH::ColorArg inColor, const JobFunction& inJobFunction, JobHandle* outJobs, JPH::uint32 inNumJobs, JPH::uint32 inNumDependencies) override;

protected:
    void QueueJob(Job* inJob) override;
    void QueueJobs(Job** inJobs, JPH::uint inNumJobs) override;
    void FreeJob(Job* inJob) override;

private:
    Job* AllocateJob(const char* inName, JPH::ColorArg inColor, const JobFunction& inJobFunction, JPH::uint32 inNumDependencies);
    Job* Pop();
    void Help();
    void CallHelpers(u32 job_count);
    static void RunHelper(void* context, u32 worker_index);

    using AvailableJobs = JPH::FixedSizeFreeList<Job>;
    AvailableJobs mJobs;

    // One step has up to cMaxPhysicsJobs, and each is queued once.
    static constexpr JPH::uint32 cQueueSize = JPH::cMaxPhysicsJobs;
    static_assert(JPH::IsPowerOf2(cQueueSize));
    JPH::Mutex mQueueMutex;
    Job* mQueue[cQueueSize];
    JPH::uint32 mQueueStart = 0;
    JPH::atomic<JPH::uint32> mQueueCount { 0 };  // written with the mutex

    JPH::atomic<u32> mHelperCount { 0 };
    YJOB_COUNTER mHelpers;  // the same for waiting
};
