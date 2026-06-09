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

TEST(Modify, ChangesPriceOfaRestingOrder) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Buy, 100, 5));

    auto result = book.modify(1, 101, 5);

    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(result->empty());                          // no cross -> no trades
    EXPECT_EQ(book.resting_order_count(), 1u);             // still one resting order
    EXPECT_EQ(book.level_at(Side::Buy, 100), nullptr);     // gone from the old price
    ASSERT_NE(book.level_at(Side::Buy, 101), nullptr);
    EXPECT_EQ(book.level_at(Side::Buy, 101)->total_quantity(), 5);
    EXPECT_EQ(book.best_bid().value(), 101);
}

TEST(Modify, ForfeitsTimePriority) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Buy, 100, 3));        // A: oldest at this level
    book.submit_limit(limit(2, Side::Buy, 100, 3));        // B: behind A

    // Re-state A at the same price; it should drop to the BACK, behind B.
    ASSERT_TRUE(book.modify(1, 100, 3).has_value());

    // A taker now hits B first, then A — proving A lost its queue position.
    auto trades = book.submit_limit(limit(9, Side::Sell, 100, 4));
    ASSERT_EQ(trades.size(), 2u);
    EXPECT_EQ(trades[0].buy_order_id, 2u);                 // B (now front)
    EXPECT_EQ(trades[1].buy_order_id, 1u);                 // A (moved to back)
}

TEST(Modify, IntoaCrossingPriceExecutesImmediately) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Sell, 100, 5));       // resting ask
    book.submit_limit(limit(2, Side::Buy, 99, 5));         // rests (99 < 100, no cross)

    auto result = book.modify(2, 101, 5);                  // bump the bid to 101 -> crosses

    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(result->size(), 1u);                         // the replacement traded
    EXPECT_EQ((*result)[0].price, 100);
    EXPECT_EQ((*result)[0].quantity, 5);
    EXPECT_TRUE(book.empty());                             // both fully filled
    EXPECT_EQ(book.resting_order_count(), 0u);
}

TEST(Modify, UnknownIdReturnsNullopt) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Buy, 100, 5));

    auto result = book.modify(999, 101, 5);

    EXPECT_FALSE(result.has_value());
    EXPECT_EQ(book.resting_order_count(), 1u);             // untouched
    EXPECT_EQ(book.best_bid().value(), 100);
}

TEST(Modify, ReducesQuantity) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Buy, 100, 5));

    ASSERT_TRUE(book.modify(1, 100, 2).has_value());

    EXPECT_EQ(book.resting_order_count(), 1u);
    EXPECT_EQ(book.level_at(Side::Buy, 100)->total_quantity(), 2);
}
