#include <gtest/gtest.h>

#include <vector>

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

TEST(OrderBook, NonCrossingLimitRestsWithNoTrades) {
    OrderBook book;
    auto trades = book.submit_limit(limit(1, Side::Buy, 99, 5));

    EXPECT_TRUE(trades.empty());
    ASSERT_TRUE(book.best_bid().has_value());
    EXPECT_EQ(book.best_bid().value(), 99);
    EXPECT_FALSE(book.best_ask().has_value());

    ASSERT_NE(book.level_at(Side::Buy, 99), nullptr);
    EXPECT_EQ(book.level_at(Side::Buy, 99)->total_quantity(), 5);
}

TEST(OrderBook, TwoSidedSpreadDoesNotCross) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Buy, 99, 5));
    book.submit_limit(limit(2, Side::Sell, 101, 7));

    ASSERT_TRUE(book.best_bid().has_value());
    ASSERT_TRUE(book.best_ask().has_value());
    EXPECT_EQ(book.best_bid().value(), 99);
    EXPECT_EQ(book.best_ask().value(), 101);
}

TEST(OrderBook, CrossingSellFillsRestingBid) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Buy, 100, 5));            // rests as a bid
    auto trades = book.submit_limit(limit(2, Side::Sell, 100, 5));  // crosses it

    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].price, 100);
    EXPECT_EQ(trades[0].quantity, 5);
    EXPECT_EQ(trades[0].buy_order_id, 1u);
    EXPECT_EQ(trades[0].sell_order_id, 2u);
    EXPECT_FALSE(book.best_bid().has_value());                 // bid consumed
    EXPECT_FALSE(book.best_ask().has_value());                 // sell fully filled
}

TEST(OrderBook, BuySweepsLevelsByPriceThenTimePriority) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Sell, 100, 3));   // ask 100, oldest
    book.submit_limit(limit(2, Side::Sell, 100, 3));   // ask 100, newer (same level)
    book.submit_limit(limit(3, Side::Sell, 101, 3));   // ask 101
    auto trades = book.submit_limit(limit(9, Side::Buy, 101, 7));

    ASSERT_EQ(trades.size(), 3u);
    // Price priority: both 100s before the 101. Time priority: order 1 before 2.
    EXPECT_EQ(trades[0].sell_order_id, 1u);
    EXPECT_EQ(trades[0].price, 100);
    EXPECT_EQ(trades[0].quantity, 3);
    EXPECT_EQ(trades[1].sell_order_id, 2u);
    EXPECT_EQ(trades[1].price, 100);
    EXPECT_EQ(trades[1].quantity, 3);
    EXPECT_EQ(trades[2].sell_order_id, 3u);
    EXPECT_EQ(trades[2].price, 101);
    EXPECT_EQ(trades[2].quantity, 1);                  // order 3 partially filled

    EXPECT_FALSE(book.best_bid().has_value());
    ASSERT_TRUE(book.best_ask().has_value());
    EXPECT_EQ(book.best_ask().value(), 101);
    ASSERT_NE(book.level_at(Side::Sell, 101), nullptr);
    EXPECT_EQ(book.level_at(Side::Sell, 101)->total_quantity(), 2);
}

TEST(OrderBook, CrossingBuyWithLeftoverRestsAsBid) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Sell, 100, 5));
    book.submit_limit(limit(2, Side::Sell, 101, 5));
    auto trades = book.submit_limit(limit(9, Side::Buy, 101, 12));  // 10 available, 2 left

    ASSERT_EQ(trades.size(), 2u);
    EXPECT_FALSE(book.best_ask().has_value());                 // all asks consumed
    ASSERT_TRUE(book.best_bid().has_value());
    EXPECT_EQ(book.best_bid().value(), 101);                   // leftover rests at its limit
    ASSERT_NE(book.level_at(Side::Buy, 101), nullptr);
    EXPECT_EQ(book.level_at(Side::Buy, 101)->total_quantity(), 2);
}

TEST(OrderBook, MatchingStopsAtFirstNonCrossingLevel) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Sell, 100, 5));
    book.submit_limit(limit(2, Side::Sell, 102, 5));           // 102 will not cross a buy @101
    auto trades = book.submit_limit(limit(9, Side::Buy, 101, 8));

    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].price, 100);
    EXPECT_EQ(trades[0].quantity, 5);

    ASSERT_TRUE(book.best_bid().has_value());
    EXPECT_EQ(book.best_bid().value(), 101);                   // 3 leftover rests
    EXPECT_EQ(book.level_at(Side::Buy, 101)->total_quantity(), 3);
    ASSERT_TRUE(book.best_ask().has_value());
    EXPECT_EQ(book.best_ask().value(), 102);                   // 102 untouched
    EXPECT_EQ(book.level_at(Side::Sell, 102)->total_quantity(), 5);
}

TEST(OrderBook, PartialFillLeavesRestingRemainderAndNeverCrosses) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Sell, 100, 5));
    auto trades = book.submit_limit(limit(2, Side::Buy, 100, 2));  // fills 2, no leftover

    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].price, 100);
    EXPECT_EQ(trades[0].quantity, 2);
    EXPECT_FALSE(book.best_bid().has_value());                 // buy fully filled
    ASSERT_TRUE(book.best_ask().has_value());
    EXPECT_EQ(book.best_ask().value(), 100);                   // 3 of the ask remains
    EXPECT_EQ(book.level_at(Side::Sell, 100)->total_quantity(), 3);
}
