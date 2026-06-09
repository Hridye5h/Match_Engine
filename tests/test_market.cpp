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

TEST(Market, BuySweepsAsksByPriceThenTime) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Sell, 100, 3));
    book.submit_limit(limit(2, Side::Sell, 101, 3));

    auto trades = book.submit_market(9, Side::Buy, 5);

    ASSERT_EQ(trades.size(), 2u);
    EXPECT_EQ(trades[0].price, 100);          // best price first
    EXPECT_EQ(trades[0].quantity, 3);
    EXPECT_EQ(trades[1].price, 101);
    EXPECT_EQ(trades[1].quantity, 2);
    // Order 1 fully consumed, order 2 has 1 left resting.
    EXPECT_EQ(book.resting_order_count(), 1u);
    ASSERT_TRUE(book.best_ask().has_value());
    EXPECT_EQ(book.best_ask().value(), 101);
    EXPECT_EQ(book.level_at(Side::Sell, 101)->total_quantity(), 1);
}

TEST(Market, UnfilledRemainderIsDiscardedNotRested) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Sell, 100, 3));   // only 3 available

    auto trades = book.submit_market(9, Side::Buy, 5); // wants 5

    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].quantity, 3);
    EXPECT_TRUE(book.empty());                 // 3 filled, 2 discarded, nothing rests
    EXPECT_EQ(book.resting_order_count(), 0u);
    EXPECT_FALSE(book.best_bid().has_value()); // a market buy must NOT become a bid
}

TEST(Market, OnEmptyBookProducesNoTrades) {
    OrderBook book;
    auto trades = book.submit_market(9, Side::Buy, 5);
    EXPECT_TRUE(trades.empty());
    EXPECT_TRUE(book.empty());
}

TEST(Market, SellHitsBidsSymmetric) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Buy, 100, 5));

    auto trades = book.submit_market(9, Side::Sell, 3);

    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].buy_order_id, 1u);     // resting buyer
    EXPECT_EQ(trades[0].sell_order_id, 9u);    // incoming market seller
    EXPECT_EQ(trades[0].price, 100);           // executes at the resting bid price
    EXPECT_EQ(trades[0].quantity, 3);
    EXPECT_EQ(book.level_at(Side::Buy, 100)->total_quantity(), 2);  // 5 - 3 remains
}

TEST(Market, TakesWhateverPriceIsAvailable) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Sell, 100, 2));
    book.submit_limit(limit(2, Side::Sell, 150, 2));   // a much worse ask

    auto trades = book.submit_market(9, Side::Buy, 4); // market takes both, any price

    ASSERT_EQ(trades.size(), 2u);
    EXPECT_EQ(trades[0].price, 100);
    EXPECT_EQ(trades[1].price, 150);           // a limit @100 would NOT have taken this
    EXPECT_TRUE(book.empty());
}
