#pragma once

#include <cstddef>
#include <istream>
#include <string>
#include <vector>

#include "OrderBook.hpp"
#include "OrderProtocol.hpp"
#include "Types.hpp"

namespace matchengine {

// Running P&L bookkeeping for a backtested strategy.
struct BacktestResult {
    Quantity    position        = 0;   // net signed position (long +, short -)
    long long   cash            = 0;   // signed cash, in price*quantity units
    Price       last_mid        = 0;   // last observed mid price, for marking
    std::size_t strategy_orders = 0;

    // Mark-to-market: realized cash plus the open position valued at the mid.
    long long pnl() const { return cash + static_cast<long long>(position) * last_mid; }
};

// Handed to the strategy so it can send marketable orders. Every fill is
// attributed to the strategy (position/cash updated), which is why the strategy
// must act through this rather than touching the book directly.
class Router {
public:
    Router(OrderBook& book, BacktestResult& result, OrderId& next_id)
        : book_(book), result_(result), next_id_(next_id) {}

    void buy(Quantity qty)  { send(Side::Buy, qty); }
    void sell(Quantity qty) { send(Side::Sell, qty); }

private:
    void send(Side side, Quantity qty) {
        if (qty <= 0) return;
        const std::vector<Trade> trades = book_.submit_market(next_id_++, side, qty);
        ++result_.strategy_orders;
        for (const Trade& t : trades) {
            const long long notional = static_cast<long long>(t.quantity) * t.price;
            if (side == Side::Buy) {
                result_.position += t.quantity;
                result_.cash     -= notional;
            } else {
                result_.position -= t.quantity;
                result_.cash     += notional;
            }
        }
    }

    OrderBook&      book_;
    BacktestResult& result_;
    OrderId&        next_id_;
};

// Replay a text market feed into `book`; after each applied command, invoke
//   strategy(const OrderBook& book, Router& router)
// so the strategy can observe and (via the router) trade. Strategy order ids
// start at `strategy_id_base` so they never collide with feed order ids.
template <typename Strategy>
BacktestResult backtest(std::istream& market, OrderBook& book, Strategy strategy,
                        OrderId strategy_id_base = 1'000'000'000ULL) {
    BacktestResult result;
    OrderId next_id = strategy_id_base;
    Router router(book, result, next_id);

    std::vector<Trade> feed_trades;     // the feed's own executions (not the strategy's)
    std::string line;
    while (std::getline(market, line)) {
        const auto cmd = parse_command(line);
        if (!cmd) continue;

        feed_trades.clear();
        apply(book, *cmd, feed_trades);

        const auto bb = book.best_bid();
        const auto ba = book.best_ask();
        if (bb && ba) {
            result.last_mid = (*bb + *ba) / 2;
        }

        const OrderBook& view = book;   // strategy observes read-only; it acts via the router
        strategy(view, router);
    }
    return result;
}

} // namespace matchengine
