#include <gtest/gtest.h>

#include <matchengine/OrderBook.hpp>

using namespace matchengine;

namespace {

Order limit(OrderId id, Side side, Price price, Quantity qty, SeqNum seq = 0) {
    Order o;
    o.id       = id;
    o.side     = side;
    o.type     = OrderType::Limit;
    o.price    = price;
    o.quantity = qty;
    o.sequence = seq;
    return o;
}

} // namespace

// --- IOC -------------------------------------------------------------------

TEST(IOC, FillsAvailableThenCancelsRemainder) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Sell, 100, 3));        // only 3 available
    auto trades = book.submit_ioc(limit(9, Side::Buy, 100, 5));  // wants 5

    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].quantity, 3);
    EXPECT_TRUE(book.empty());                              // remainder (2) not rested
    EXPECT_EQ(book.resting_order_count(), 0u);
}

TEST(IOC, FullyFillsWhenLiquiditySuffices) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Sell, 100, 10));
    auto trades = book.submit_ioc(limit(9, Side::Buy, 100, 4));

    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].quantity, 4);
    ASSERT_NE(book.level_at(Side::Sell, 100), nullptr);
    EXPECT_EQ(book.level_at(Side::Sell, 100)->total_quantity(), 6);  // ask remainder rests
    EXPECT_FALSE(book.best_bid().has_value());              // IOC itself never rests
}

TEST(IOC, NoCrossProducesNothingAndDoesNotRest) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Sell, 100, 5));
    auto trades = book.submit_ioc(limit(9, Side::Buy, 99, 5));   // 99 < 100, no cross

    EXPECT_TRUE(trades.empty());
    EXPECT_FALSE(book.best_bid().has_value());
    EXPECT_EQ(book.resting_order_count(), 1u);              // the ask is untouched
}

// --- FOK -------------------------------------------------------------------

TEST(FOK, ExecutesWhenFullyFillable) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Sell, 100, 5));
    book.submit_limit(limit(2, Side::Sell, 101, 5));
    auto trades = book.submit_fok(limit(9, Side::Buy, 101, 8));  // 10 available >= 8

    ASSERT_EQ(trades.size(), 2u);
    EXPECT_EQ(trades[0].quantity, 5);                      // 5 @100
    EXPECT_EQ(trades[1].quantity, 3);                      // 3 @101
    EXPECT_EQ(book.level_at(Side::Sell, 101)->total_quantity(), 2);
}

TEST(FOK, KilledWhenInsufficientLiquidityLeavesBookUntouched) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Sell, 100, 3));        // only 3 available
    auto trades = book.submit_fok(limit(9, Side::Buy, 100, 5));  // needs 5

    EXPECT_TRUE(trades.empty());                           // killed
    ASSERT_NE(book.level_at(Side::Sell, 100), nullptr);
    EXPECT_EQ(book.level_at(Side::Sell, 100)->total_quantity(), 3);  // NOT consumed
    EXPECT_EQ(book.resting_order_count(), 1u);
}

TEST(FOK, ExactlyFillableExecutes) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Sell, 100, 5));
    auto trades = book.submit_fok(limit(9, Side::Buy, 100, 5));

    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].quantity, 5);
    EXPECT_TRUE(book.empty());
}

TEST(FOK, NeverPartiallyExecutesEvenWhenSomeLiquidityCrosses) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Sell, 100, 3));        // crosses a buy @101
    book.submit_limit(limit(2, Side::Sell, 102, 3));        // does NOT cross a buy @101
    auto trades = book.submit_fok(limit(9, Side::Buy, 101, 5));  // only 3 reachable < 5

    EXPECT_TRUE(trades.empty());                           // killed
    // KEY: the 3 @100 that DID cross must remain completely untouched.
    EXPECT_EQ(book.level_at(Side::Sell, 100)->total_quantity(), 3);
    EXPECT_EQ(book.level_at(Side::Sell, 102)->total_quantity(), 3);
    EXPECT_EQ(book.resting_order_count(), 2u);
}
