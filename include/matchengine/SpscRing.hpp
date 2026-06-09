#pragma once

#include <atomic>
#include <cassert>
#include <cstddef>
#include <vector>

namespace matchengine {

// A bounded, lock-free single-producer / single-consumer (SPSC) ring buffer.
//
// Exactly ONE thread calls try_push and exactly ONE (other) thread calls
// try_pop. That single-writer-per-cursor rule is what lets us synchronize with
// two atomics and acquire/release ordering instead of a lock:
//
//   - The producer owns `tail_` (write cursor); the consumer owns `head_`
//     (read cursor). Each cursor has exactly one writer, so a thread reads its
//     OWN cursor with relaxed ordering and the OTHER thread's cursor with
//     acquire.
//   - try_push writes the slot, then RELEASE-stores tail_. try_pop ACQUIRE-loads
//     tail_ before reading the slot — that release/acquire pair is the
//     happens-before edge that publishes the slot's bytes to the consumer.
//     Symmetrically, head_ publishes "this slot is free again" to the producer.
//   - head_ and tail_ live on separate cache lines (alignas) so the producer and
//     consumer don't ping-pong a single line back and forth (false sharing).
//   - Capacity is a power of two, so wraparound is a cheap mask instead of a
//     modulo; one slot is always left empty to distinguish "full" from "empty".
template <typename T>
class SpscRing {
public:
    explicit SpscRing(std::size_t capacity)
        : mask_(capacity - 1), buffer_(capacity) {
        assert(capacity >= 2 && (capacity & (capacity - 1)) == 0 &&
               "SpscRing capacity must be a power of two >= 2");
    }

    // Producer side. Returns false if the ring is full (the caller decides
    // whether to spin, back off, or drop).
    bool try_push(const T& item) {
        const std::size_t tail = tail_.load(std::memory_order_relaxed);   // own cursor
        const std::size_t next = (tail + 1) & mask_;
        if (next == head_.load(std::memory_order_acquire)) {
            return false;                                                 // full
        }
        buffer_[tail] = item;
        tail_.store(next, std::memory_order_release);                     // publish the write
        return true;
    }

    // Consumer side. Returns false if the ring is empty.
    bool try_pop(T& out) {
        const std::size_t head = head_.load(std::memory_order_relaxed);   // own cursor
        if (head == tail_.load(std::memory_order_acquire)) {
            return false;                                                 // empty
        }
        out = buffer_[head];
        head_.store((head + 1) & mask_, std::memory_order_release);       // free the slot
        return true;
    }

private:
    const std::size_t mask_;
    std::vector<T>    buffer_;
    alignas(64) std::atomic<std::size_t> head_{0};   // consumer's cursor (next to read)
    alignas(64) std::atomic<std::size_t> tail_{0};   // producer's cursor (next to write)
};

} // namespace matchengine
