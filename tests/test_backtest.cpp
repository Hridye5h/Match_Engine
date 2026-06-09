#include <gtest/gtest.h>

#include <sstream>

#include <matchengine/Backtest.hpp>

using namespace matchengine;

namespace {

// Buys `qty` on its first tick (if an ask exists), sells `qty` on its second
// (if a bid exists). Deterministic, so we can assert exact P&L.
struct BuyThenSell {
    Quantity qty;
    int      step = 0;
    void operator()(const OrderBook& book, Router& router) {
        if (step == 0 && book.best_ask().has_value())      router.buy(qty);
        else if (step == 1 && book.best_bid().has_value()) router.sell(qty);
        ++step;
    }
};

} // namespace

TEST(Backtest, BuyThenSellTracksPositionAndCash) {
    OrderBook book(0, 1000);
    std::istringstream market(
        "LIMIT,1,S,100,10\n"   // ask 100 -> strategy buys 5 @100 (pos +5, cash -500)
        "LIMIT,2,B,98,10\n");  // bid 98  -> strategy sells 5 @98 (pos 0, cash +490)

    auto r = backtest(market, book, BuyThenSell{5});

    EXPECT_EQ(r.position, 0);
    EXPECT_EQ(r.cash, -10);            // crossed the spread twice -> lost 2 ticks * 5
    EXPECT_EQ(r.strategy_orders, 2u);
    EXPECT_EQ(r.pnl(), -10);           // flat, so P&L == cash
}

TEST(Backtest, ProfitWhenBuyingLowThenSellingHigh) {
    OrderBook book(0, 1000);
    std::istringstream market(
        "LIMIT,1,S,100,1\n"    // ask 100x1 -> strategy buys 1 @100 (ask fully consumed)
        "LIMIT,2,B,105,10\n"); // bid 105 rests (no ask left) -> strategy sells 1 @105

    auto r = backtest(market, book, BuyThenSell{1});

    EXPECT_EQ(r.position, 0);
    EXPECT_EQ(r.cash, 5);              // bought 100, sold 105
    EXPECT_EQ(r.pnl(), 5);
    EXPECT_EQ(r.strategy_orders, 2u);
}

TEST(Backtest, IdleStrategyTradesNothing) {
    struct Noop { void operator()(const OrderBook&, Router&) {} };
    OrderBook book(0, 1000);
    std::istringstream market("LIMIT,1,S,100,10\nLIMIT,2,B,98,10\n");

    auto r = backtest(market, book, Noop{});

    EXPECT_EQ(r.position, 0);
    EXPECT_EQ(r.cash, 0);
    EXPECT_EQ(r.strategy_orders, 0u);
    EXPECT_EQ(r.pnl(), 0);
}

TEST(Backtest, OpenPositionIsMarkedToMid) {
    // Buys 1 and never sells; P&L is the open position marked at the last mid.
    struct BuyAndHold {
        int step = 0;
        void operator()(const OrderBook& book, Router& router) {
            if (step == 0 && book.best_ask().has_value()) router.buy(1);
            ++step;
        }
    };
    OrderBook book(0, 1000);
    std::istringstream market(
        "LIMIT,1,S,104,10\n"   // strategy buys 1 @104 (pos +1, cash -104)
        "LIMIT,2,B,100,10\n"); // bid 100 rests (no cross); mid = (100 + 104)/2 = 102

    auto r = backtest(market, book, BuyAndHold{});

    EXPECT_EQ(r.position, 1);
    EXPECT_EQ(r.cash, -104);
    EXPECT_EQ(r.last_mid, 102);
    EXPECT_EQ(r.pnl(), -2);            // -104 cash + 1 * 102 mid = -2 unrealized
}
