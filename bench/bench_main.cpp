// Single-thread benchmark for the matching engine.
//
// Honest-measurement methodology:
//   * The order stream is generated UP FRONT and excluded from timing.
//   * Throughput times the whole batch with ONE clock pair (per-call clock cost
//     amortized to ~0).
//   * Latency is per-submit with steady_clock. On Windows steady_clock resolves
//     via QueryPerformanceCounter (~100 ns), so sub-µs latencies sit at the
//     resolution floor; rdtsc would be the finer-grained refinement.
//   * A trade checksum is printed so the optimizer cannot elide the work.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <vector>

#include <matchengine/OrderBook.hpp>

#include "workload.hpp"

using namespace matchengine;
using Clock = std::chrono::steady_clock;

namespace {

std::uint64_t pct(const std::vector<std::uint64_t>& sorted, double p) {
    return sorted[static_cast<std::size_t>(p * static_cast<double>(sorted.size() - 1))];
}

} // namespace

int main() {
    constexpr std::size_t N = 1'000'000;
    const std::vector<Order> orders = bench::make_orders(N, 9900, 10100);

    std::uint64_t total_trades = 0;
    std::vector<Trade> buf;                 // reused across submits: no per-call allocation
    buf.reserve(64);

    // --- Throughput: one clock pair around the whole batch -----------------
    {
        OrderBook book(9900, 10100);        // tight tick band — the ticked array's premise
        const auto t0 = Clock::now();
        for (const Order& o : orders) {
            buf.clear();
            book.submit_limit(o, buf);
            total_trades += buf.size();
        }
        const auto t1 = Clock::now();
        const double secs = std::chrono::duration<double>(t1 - t0).count();
        std::printf("Throughput : %.2f M orders/sec  (%llu orders, %.3f s, %llu trades)\n",
                    static_cast<double>(N) / secs / 1e6,
                    static_cast<unsigned long long>(N), secs,
                    static_cast<unsigned long long>(total_trades));
    }

    // --- Latency: per-submit timing, exact percentiles from a sorted vector -
    {
        OrderBook book(9900, 10100);
        std::vector<std::uint64_t> lat;
        lat.reserve(N);
        for (const Order& o : orders) {
            buf.clear();
            const auto t0 = Clock::now();
            book.submit_limit(o, buf);
            const auto t1 = Clock::now();
            lat.push_back(static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()));
            total_trades += buf.size();
        }
        std::sort(lat.begin(), lat.end());
        std::printf("Latency ns : p50=%llu  p90=%llu  p99=%llu  p999=%llu  max=%llu\n",
                    static_cast<unsigned long long>(pct(lat, 0.50)),
                    static_cast<unsigned long long>(pct(lat, 0.90)),
                    static_cast<unsigned long long>(pct(lat, 0.99)),
                    static_cast<unsigned long long>(pct(lat, 0.999)),
                    static_cast<unsigned long long>(lat.back()));
    }

    std::printf("(checksum trades=%llu)\n", static_cast<unsigned long long>(total_trades));
    return 0;
}
