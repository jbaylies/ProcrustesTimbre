/*
    ProcrustesTimbre - real-time orthogonal Procrustes timbre mapping
    Copyright (c) 2026 ProcrustesTimbre contributors. MIT License, see LICENSE.
*/

#include "dsp/SolverWorker.h"

namespace procrustes
{

SolverWorker::SolverWorker()
    : thread ([this] { run(); })
{
}

SolverWorker::~SolverWorker()
{
    {
        const std::scoped_lock lock (mutex);
        quit = true;
    }
    wake.notify_all();
    thread.join();
}

void SolverWorker::request (std::vector<Anchor> anchors, const SolveOptions& options)
{
    {
        const std::scoped_lock lock (mutex);
        pending = Job { std::move (anchors), options };
    }
    wake.notify_all();
}

SolveResult SolverWorker::latestResult() const
{
    const std::scoped_lock lock (mutex);
    return latest;
}

void SolverWorker::waitUntilIdle()
{
    std::unique_lock lock (mutex);
    idle.wait (lock, [this] { return ! pending.has_value() && ! busy; });
}

void SolverWorker::run()
{
    std::uint32_t published = 0;
    for (;;)
    {
        Job job;
        {
            std::unique_lock lock (mutex);
            wake.wait (lock, [this] { return quit || pending.has_value(); });
            if (quit)
                return;
            job = std::move (*pending);
            pending.reset();
            busy = true;
        }

        SolveResult result = solveProcrustes (job.anchors, job.options);
        result.model.generation = ++published;

        // Only this thread writes the triple buffer
        models.back() = result.model;
        models.publish();

        {
            const std::scoped_lock lock (mutex);
            latest = std::move (result);
            busy = false;
        }
        generation.fetch_add (1, std::memory_order_release);
        idle.notify_all();
    }
}

} // namespace procrustes
