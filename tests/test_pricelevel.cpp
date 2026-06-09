#include <gtest/gtest.h>

#include <matchengine/PriceLevel.hpp>

using namespace matchengine;

namespace {

// Small helper so each test reads as intent, not boilerplate.
Order limit(OrderId id, Side side, Price price, Quantity qty, SeqNum seq) {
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

// --- Order -----------------------------------------------------------------

TEST(Order, DefaultsAreZeroedAndFilled) {
    Order o;
    EXPECT_EQ(o.id, 0u);
    EXPECT_EQ(o.quantity, 0);
    EXPECT_TRUE(o.is_filled());                 // 0 remaining == filled
}

TEST(Order, NonZeroQuantityIsNotFilled) {
    Order o = limit(1, Side::Buy, 100, 5, 1);
    EXPECT_FALSE(o.is_filled());
    EXPECT_EQ(o.quantity, 5);
}

// --- PriceLevel ------------------------------------------------------------

TEST(PriceLevel, StartsEmpty) {
    PriceLevel level(100);
    EXPECT_EQ(level.price(), 100);
    EXPECT_TRUE(level.empty());
    EXPECT_EQ(level.count(), 0u);
    EXPECT_EQ(level.total_quantity(), 0);
}

TEST(PriceLevel, AddTracksCountAndTotalQuantity) {
    PriceLevel level(100);
    level.add(limit(1, Side::Sell, 100, 5, 1));
    level.add(limit(2, Side::Sell, 100, 7, 2));

    EXPECT_FALSE(level.empty());
    EXPECT_EQ(level.count(), 2u);
    EXPECT_EQ(level.total_quantity(), 12);      // 5 + 7
}

TEST(PriceLevel, FrontIsOldestOrderFifo) {
    PriceLevel level(100);
    level.add(limit(1, Side::Sell, 100, 5, 1));   // arrives first
    level.add(limit(2, Side::Sell, 100, 7, 2));   // arrives second

    // Time priority: the first order added sits at the front.
    EXPECT_EQ(level.front().id, 1u);
}

TEST(PriceLevel, ReduceFrontIsaPartialFill) {
    PriceLevel level(100);
    level.add(limit(1, Side::Sell, 100, 5, 1));

    level.reduce_front(2);                        // fill 2 of 5
    EXPECT_EQ(level.front().quantity, 3);         // 3 remaining, still resting
    EXPECT_EQ(level.total_quantity(), 3);
    EXPECT_EQ(level.count(), 1u);
}

TEST(PriceLevel, PopFrontRemovesOldestAndPreservesFifo) {
    PriceLevel level(100);
    level.add(limit(1, Side::Sell, 100, 5, 1));
    level.add(limit(2, Side::Sell, 100, 7, 2));

    level.pop_front();                            // order 1 fully filled and gone
    EXPECT_EQ(level.count(), 1u);
    EXPECT_EQ(level.total_quantity(), 7);
    EXPECT_EQ(level.front().id, 2u);              // order 2 is now oldest
}

TEST(PriceLevel, RemoveByIteratorCancelsInPlace) {
    PriceLevel level(100);
    auto it1 = level.add(limit(1, Side::Sell, 100, 5, 1));
    level.add(limit(2, Side::Sell, 100, 7, 2));

    // This is the O(1)-cancel mechanism we will lean on in Phase 2: given the
    // node's iterator, removal is constant time and leaves FIFO order intact.
    level.remove(it1);
    EXPECT_EQ(level.count(), 1u);
    EXPECT_EQ(level.total_quantity(), 7);
    EXPECT_EQ(level.front().id, 2u);
}
