/*
    ProcrustesTimbre - real-time orthogonal Procrustes timbre mapping
    Copyright (c) 2026 ProcrustesTimbre contributors. MIT License, see LICENSE.
*/

#pragma once

#include <array>
#include <atomic>
#include <cstddef>

namespace procrustes
{

#if defined(_MSC_VER)
 #pragma warning(push)
 #pragma warning(disable : 4324) // padded to keep the indices on separate cache lines, on purpose
#endif

/** A fixed-capacity single-producer single-consumer ring of trivially
    copyable values. push() and pop() never block or allocate; push() drops
    the value when the ring is full. Capacity must be a power of two. */
template <typename T, size_t Capacity>
class SpscQueue
{
    static_assert ((Capacity & (Capacity - 1)) == 0, "Capacity must be a power of two");

public:
    /** Producer thread only. Returns false (and drops the value) when full. */
    bool push (const T& value) noexcept
    {
        const auto w = writeIndex.load (std::memory_order_relaxed);
        if (w - readIndex.load (std::memory_order_acquire) >= Capacity)
            return false;
        slots[w & (Capacity - 1)] = value;
        writeIndex.store (w + 1, std::memory_order_release);
        return true;
    }

    /** Consumer thread only. Returns false when empty. */
    bool pop (T& value) noexcept
    {
        const auto r = readIndex.load (std::memory_order_relaxed);
        if (r == writeIndex.load (std::memory_order_acquire))
            return false;
        value = slots[r & (Capacity - 1)];
        readIndex.store (r + 1, std::memory_order_release);
        return true;
    }

private:
    std::array<T, Capacity> slots {};
    alignas (64) std::atomic<size_t> writeIndex { 0 };
    alignas (64) std::atomic<size_t> readIndex { 0 };
};

#if defined(_MSC_VER)
 #pragma warning(pop)
#endif

} // namespace procrustes
