// Benchmark harness for the matching engine.
//
// Honest-measurement methodology:
//   * The order stream is generated UP FRONT and excluded from timing.
//   * Throughput times the whole batch with ONE clock pair, so the per-call
//     clock cost is amortized to ~0.
//   * Latency is measured per-submit with steady_clock. On Windows steady_clock
//     resolves via QueryPerformanceCounter and the clock read itself costs
//     ~tens of ns, so the reported latencies INCLUDE that overhead. For
//     sub-clock-overhead latency you would switch to rdtsc — a later refinement.
//   * A trade checksum is printed so the optimizer cannot elide the work.
//
// Workload: N limit orders; random side; prices uniform across a bounded tick
// band; quantities 1..100; fixed PRNG seed so before/after runs are comparable.
// (uniform_int_distribution output is stdlib-specific, but identical across runs
// with the same compiler — which is all a before/after comparison needs.)

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <random>
#include <vector>

#include <matchengine/OrderBook.hpp>

using namespace matchengine;
using Clock = std::chrono::steady_clock;

namespace {

std::vector<Order> make_orders(std::size_t n) {
    std::mt19937_64 rng(42);                                  // fixed seed
    std::uniform_int_distribution<int>      side_d(0, 1);
    std::uniform_int_distribution<Price>    price_d(9900, 10100);   // 201-tick band
    std::uniform_int_distribution<Quantity> qty_d(1, 100);

    std::vector<Order> orders;
    orders.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        Order o;
        o.id       = static_cast<OrderId>(i + 1);
        o.side     = side_d(rng) ? Side::Buy : Side::Sell;
        o.type     = OrderType::Limit;
        o.price    = price_d(rng);
        o.quantity = qty_d(rng);
        o.sequence = i + 1;
        orders.push_back(o);
    }
    return orders;
}

std::uint64_t pct(const std::vector<std::uint64_t>& sorted, double p) {
    return sorted[static_cast<std::size_t>(p * static_cast<double>(sorted.size() - 1))];
}

} // namespace

int main() {
    constexpr std::size_t N = 1'000'000;
    const std::vector<Order> orders = make_orders(N);

    std::uint64_t total_trades = 0;
    std::vector<Trade> buf;                 // reused across submits: no per-call allocation
    buf.reserve(64);

    // --- Throughput: one clock pair around the whole batch -----------------
    {
        OrderBook book(9900, 10100);   // tight tick band — the ticked array's premise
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
        OrderBook book(9900, 10100);   // tight tick band — the ticked array's premise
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
