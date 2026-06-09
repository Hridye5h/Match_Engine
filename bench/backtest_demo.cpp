// Tiny backtester demo: render a random order flow as a text market feed, replay
// it through the engine, and run a toy momentum strategy over the book.
//
// The P&L number is NOT meaningful (a toy strategy on random flow), but the demo
// exercises the whole Phase 4 stack end-to-end: text protocol -> parser -> order
// book -> strategy -> P&L bookkeeping.

#include <cstdio>
#include <sstream>
#include <vector>

#include <matchengine/Backtest.hpp>
#include <matchengine/OrderBook.hpp>

#include "workload.hpp"

using namespace matchengine;

namespace {

// Toy momentum: buy 1 when the mid ticks up, sell 1 when it ticks down.
struct Momentum {
    bool  have_last = false;
    Price last_mid  = 0;
    void operator()(const OrderBook& book, Router& router) {
        const auto bb = book.best_bid();
        const auto ba = book.best_ask();
        if (!bb || !ba) return;
        const Price mid = (*bb + *ba) / 2;
        if (have_last) {
            if (mid > last_mid)      router.buy(1);
            else if (mid < last_mid) router.sell(1);
        }
        have_last = true;
        last_mid  = mid;
    }
};

} // namespace

int main() {
    constexpr std::size_t N = 100000;
    const std::vector<Order> orders = bench::make_orders(N, 9900, 10100);

    // Render the order flow as the text protocol (so the parser is in the loop).
    std::ostringstream feed;
    for (const Order& o : orders) {
        feed << "LIMIT," << o.id << ',' << (o.side == Side::Buy ? 'B' : 'S')
             << ',' << o.price << ',' << o.quantity << '\n';
    }
    std::istringstream market(feed.str());

    OrderBook book(9900, 10100);
    const BacktestResult r = backtest(market, book, Momentum{});

    std::printf("Backtest (toy momentum over %llu market events):\n",
                static_cast<unsigned long long>(N));
    std::printf("  strategy orders : %llu\n", static_cast<unsigned long long>(r.strategy_orders));
    std::printf("  ending position : %lld\n", static_cast<long long>(r.position));
    std::printf("  cash            : %lld\n", static_cast<long long>(r.cash));
    std::printf("  mark-to-market  : %lld  (mid = %lld)\n",
                r.pnl(), static_cast<long long>(r.last_mid));
    return 0;
}
