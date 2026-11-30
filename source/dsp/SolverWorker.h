/*
    ProcrustesTimbre - real-time orthogonal Procrustes timbre mapping
    Copyright (c) 2026 ProcrustesTimbre contributors. MIT License, see LICENSE.
*/

#pragma once

#include "dsp/ProcrustesSolver.h"
#include "dsp/TripleBuffer.h"

#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>

namespace procrustes
{

/** Solves on its own thread and hands the model to the audio thread through
    a wait-free triple buffer. Requests that arrive while a solve runs are
    coalesced: only the newest one is solved next.

    The audio thread calls readModel(); any other thread may call request()
    and latestResult(). */
class SolverWorker
{
public:
    SolverWorker();
    ~SolverWorker();

    /** Queues a solve of these anchors. An empty list publishes "no model". */
    void request (std::vector<Anchor> anchors, const SolveOptions& options);

    /** Audio thread only: the newest published model. */
    TransformModel readModel() noexcept { return models.read(); }

    /** The newest result, for the UI; generation counts finished solves. */
    SolveResult latestResult() const;
    std::uint32_t getGeneration() const noexcept { return generation.load (std::memory_order_acquire); }

    /** Blocks until every queued request is solved (tests and state loading). */
    void waitUntilIdle();

private:
    void run();

    struct Job
    {
        std::vector<Anchor> anchors;
        SolveOptions options;
    };

    mutable std::mutex mutex;
    std::condition_variable wake, idle;
    std::optional<Job> pending;
    bool busy = false, quit = false;
    SolveResult latest;
    std::atomic<std::uint32_t> generation { 0 };
    TripleBuffer<TransformModel> models;
    std::thread thread;
};

} // namespace procrustes
