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

TEST(Depth, EmptySideIsEmpty) {
    OrderBook book;
    EXPECT_TRUE(book.depth(Side::Buy, 5).empty());
    EXPECT_TRUE(book.depth(Side::Sell, 5).empty());
}

TEST(Depth, AggregatesQuantityPerPriceBestFirst) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Buy, 100, 5));
    book.submit_limit(limit(2, Side::Buy, 100, 3));    // same level -> aggregate to 8
    book.submit_limit(limit(3, Side::Buy, 99, 4));

    auto d = book.depth(Side::Buy, 10);
    ASSERT_EQ(d.size(), 2u);
    EXPECT_EQ(d[0].price, 100);                          // best (highest) bid first
    EXPECT_EQ(d[0].quantity, 8);
    EXPECT_EQ(d[1].price, 99);
    EXPECT_EQ(d[1].quantity, 4);
}

TEST(Depth, RespectsMaxLevels) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Sell, 100, 1));
    book.submit_limit(limit(2, Side::Sell, 101, 1));
    book.submit_limit(limit(3, Side::Sell, 102, 1));

    auto d = book.depth(Side::Sell, 2);
    ASSERT_EQ(d.size(), 2u);                             // capped at 2
    EXPECT_EQ(d[0].price, 100);                          // lowest ask first
    EXPECT_EQ(d[1].price, 101);
}

TEST(Depth, AsksAscendingBidsDescending) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Buy, 100, 1));
    book.submit_limit(limit(2, Side::Buy, 98, 1));
    book.submit_limit(limit(3, Side::Sell, 101, 1));
    book.submit_limit(limit(4, Side::Sell, 103, 1));

    auto bids = book.depth(Side::Buy, 10);
    auto asks = book.depth(Side::Sell, 10);
    ASSERT_EQ(bids.size(), 2u);
    EXPECT_EQ(bids[0].price, 100);
    EXPECT_EQ(bids[1].price, 98);
    ASSERT_EQ(asks.size(), 2u);
    EXPECT_EQ(asks[0].price, 101);
    EXPECT_EQ(asks[1].price, 103);
}

TEST(Snapshot, CapturesBothSidesBestFirst) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Buy, 100, 5));
    book.submit_limit(limit(2, Side::Sell, 101, 7));

    auto snap = book.snapshot();
    ASSERT_EQ(snap.bids.size(), 1u);
    EXPECT_EQ(snap.bids[0].price, 100);
    EXPECT_EQ(snap.bids[0].quantity, 5);
    ASSERT_EQ(snap.asks.size(), 1u);
    EXPECT_EQ(snap.asks[0].price, 101);
    EXPECT_EQ(snap.asks[0].quantity, 7);
}
