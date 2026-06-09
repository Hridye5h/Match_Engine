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

TEST(Cancel, RemovesRestingOrderAndDropsEmptyLevel) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Buy, 100, 5));
    EXPECT_EQ(book.resting_order_count(), 1u);

    EXPECT_TRUE(book.cancel(1));
    EXPECT_EQ(book.resting_order_count(), 0u);
    EXPECT_FALSE(book.best_bid().has_value());
    EXPECT_EQ(book.level_at(Side::Buy, 100), nullptr);     // level dropped when it emptied
}

TEST(Cancel, UnknownIdIsaNoOp) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Buy, 100, 5));

    EXPECT_FALSE(book.cancel(999));
    EXPECT_EQ(book.resting_order_count(), 1u);             // unchanged
    ASSERT_TRUE(book.best_bid().has_value());
    EXPECT_EQ(book.best_bid().value(), 100);
}

TEST(Cancel, OneOfManyAtALevelKeepsFifoOfTheRest) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Buy, 100, 3));        // oldest
    book.submit_limit(limit(2, Side::Buy, 100, 4));        // middle
    book.submit_limit(limit(3, Side::Buy, 100, 5));        // newest
    EXPECT_EQ(book.resting_order_count(), 3u);

    EXPECT_TRUE(book.cancel(2));                            // cancel the middle order
    EXPECT_EQ(book.resting_order_count(), 2u);
    ASSERT_NE(book.level_at(Side::Buy, 100), nullptr);
    EXPECT_EQ(book.level_at(Side::Buy, 100)->count(), 2u);
    EXPECT_EQ(book.level_at(Side::Buy, 100)->total_quantity(), 8);   // 3 + 5

    // The survivors still match in FIFO order: order 1 (oldest) before order 3.
    auto trades = book.submit_limit(limit(9, Side::Sell, 100, 8));
    ASSERT_EQ(trades.size(), 2u);
    EXPECT_EQ(trades[0].buy_order_id, 1u);
    EXPECT_EQ(trades[1].buy_order_id, 3u);
}

TEST(Cancel, LastOrderAtTopLevelMakesBboFallThrough) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Buy, 101, 5));        // best bid
    book.submit_limit(limit(2, Side::Buy, 100, 5));        // level below
    ASSERT_TRUE(book.best_bid().has_value());
    EXPECT_EQ(book.best_bid().value(), 101);

    EXPECT_TRUE(book.cancel(1));
    ASSERT_TRUE(book.best_bid().has_value());
    EXPECT_EQ(book.best_bid().value(), 100);               // BBO falls to the next level
    EXPECT_EQ(book.level_at(Side::Buy, 101), nullptr);
}

// The key sync test: an order consumed by matching must already be gone from the
// index, so cancelling it is a safe no-op (not a dangling-iterator crash).
TEST(Cancel, FilledOrderIsAlreadyDeregistered) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Sell, 100, 5));       // rests as an ask
    EXPECT_EQ(book.resting_order_count(), 1u);

    auto trades = book.submit_limit(limit(2, Side::Buy, 100, 5));  // fully consumes order 1
    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(book.resting_order_count(), 0u);             // index stayed in sync

    EXPECT_FALSE(book.cancel(1));                          // already gone -> no-op
    EXPECT_TRUE(book.empty());
}

TEST(Cancel, PartiallyFilledRestingOrderCancelsTheRemainder) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Sell, 100, 5));       // ask of 5
    book.submit_limit(limit(2, Side::Buy, 100, 2));        // consumes 2; 3 remain resting
    EXPECT_EQ(book.resting_order_count(), 1u);             // order 1 still resting (partial)
    EXPECT_EQ(book.level_at(Side::Sell, 100)->total_quantity(), 3);

    EXPECT_TRUE(book.cancel(1));                            // cancel the remaining 3
    EXPECT_EQ(book.resting_order_count(), 0u);
    EXPECT_TRUE(book.empty());
}

TEST(Cancel, LevelCanBeRecreatedAfterCancel) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Buy, 100, 5));
    EXPECT_TRUE(book.cancel(1));
    EXPECT_EQ(book.level_at(Side::Buy, 100), nullptr);

    book.submit_limit(limit(2, Side::Buy, 100, 7));        // same price level, rebuilt
    ASSERT_NE(book.level_at(Side::Buy, 100), nullptr);
    EXPECT_EQ(book.level_at(Side::Buy, 100)->total_quantity(), 7);
    EXPECT_EQ(book.resting_order_count(), 1u);
}
