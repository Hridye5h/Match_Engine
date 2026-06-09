// Two-thread feed -> match pipeline.
//
// A FEED thread (producer) streams pre-generated orders into a lock-free SPSC
// ring; the MATCHING thread (consumer) pops them and runs the single-threaded
// engine. This is the real architecture: feed/parse decoupled from matching,
// while matching itself stays single-threaded and deterministic.
//
// Note on the number: with orders pre-generated, the ring is pure overhead, so
// this is expected to be at best comparable to the single-thread benchmark — the
// queue's payoff is REALISM (a real feed thread would parse network/file data,
// overlapping that cost with matching). We report it honestly.

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <thread>
#include <vector>

#include <matchengine/OrderBook.hpp>
#include <matchengine/SpscRing.hpp>

#include "workload.hpp"

using namespace matchengine;
using Clock = std::chrono::steady_clock;

int main() {
    constexpr std::size_t N    = 1'000'000;
    constexpr std::size_t RING = 1u << 14;   // 16384 slots (power of two)

    const std::vector<Order> orders = bench::make_orders(N, 9900, 10100);

    SpscRing<Order> ring(RING);
    std::uint64_t total_trades = 0;          // written only by the matching thread

    const auto t0 = Clock::now();

    // Consumer: the single-threaded deterministic matching core.
    std::thread matcher([&] {
        OrderBook book(9900, 10100);
        std::vector<Trade> buf;
        std::size_t consumed = 0;
        Order o;
        while (consumed < N) {
            if (ring.try_pop(o)) {
                buf.clear();
                book.submit_limit(o, buf);
                total_trades += buf.size();
                ++consumed;
            }
            // else: ring momentarily empty — spin (a real system might back off)
        }
    });

    // Producer: push the whole stream, spinning when the ring is full.
    for (const Order& o : orders) {
        while (!ring.try_push(o)) {
            // spin until the matcher frees a slot
        }
    }

    matcher.join();
    const auto t1 = Clock::now();

    const double secs = std::chrono::duration<double>(t1 - t0).count();
    std::printf("Feed->match pipeline: %.2f M orders/sec  (%llu orders, %.3f s, %llu trades)\n",
                static_cast<double>(N) / secs / 1e6,
                static_cast<unsigned long long>(N), secs,
                static_cast<unsigned long long>(total_trades));
    return 0;
}
