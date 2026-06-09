#include <gtest/gtest.h>

#include <initializer_list>
#include <vector>

#include <matchengine/Matching.hpp>
#include <matchengine/OrderPool.hpp>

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

// --- crossing condition (no book state) ------------------------------------

TEST(Crosses, BuyCrossesAsksAtOrBelowItsLimit) {
    EXPECT_TRUE (crosses(Side::Buy, 105, 100));   // ask 100 <= buy 105
    EXPECT_TRUE (crosses(Side::Buy, 100, 100));   // equal prices cross
    EXPECT_FALSE(crosses(Side::Buy,  99, 100));   // ask 100 > buy 99
}

TEST(Crosses, SellCrossesBidsAtOrAboveItsLimit) {
    EXPECT_TRUE (crosses(Side::Sell,  95, 100));  // bid 100 >= sell 95
    EXPECT_TRUE (crosses(Side::Sell, 100, 100));  // equal prices cross
    EXPECT_FALSE(crosses(Side::Sell, 101, 100));  // bid 100 < sell 101
}

// --- matching against a level ----------------------------------------------

class MatchAtLevelTest : public ::testing::Test {
protected:
    OrderPool pool;

    // Build a price level pre-loaded with resting orders (added in FIFO order).
    // Nodes live in `pool`, which outlives each test method.
    PriceLevel level_with(Price price, std::initializer_list<Order> orders) {
        PriceLevel lvl(price, &pool);
        for (const auto& o : orders) {
            lvl.add(o);
        }
        return lvl;
    }
};

TEST_F(MatchAtLevelTest, IncomingSmallerThanResting_PartiallyFillsResting) {
    PriceLevel lvl = level_with(100, { limit(1, Side::Sell, 100, 10) });
    Order incoming = limit(2, Side::Buy, 105, 4);
    std::vector<Trade> trades;

    match_at_level(incoming, lvl, trades);

    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].price, 100);              // executes at RESTING price (improvement)
    EXPECT_EQ(trades[0].quantity, 4);
    EXPECT_EQ(trades[0].buy_order_id, 2u);
    EXPECT_EQ(trades[0].sell_order_id, 1u);
    EXPECT_TRUE(incoming.is_filled());            // incoming fully filled
    EXPECT_EQ(lvl.front().quantity, 6);           // resting 10 -> 6, still on book
    EXPECT_EQ(lvl.count(), 1u);
}

TEST_F(MatchAtLevelTest, ExactMatch_BothFilled_LevelEmpty) {
    PriceLevel lvl = level_with(100, { limit(1, Side::Sell, 100, 5) });
    Order incoming = limit(2, Side::Buy, 100, 5);
    std::vector<Trade> trades;

    match_at_level(incoming, lvl, trades);

    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].quantity, 5);
    EXPECT_TRUE(incoming.is_filled());
    EXPECT_TRUE(lvl.empty());
}

TEST_F(MatchAtLevelTest, IncomingSweepsMultipleResting_InFifoOrder) {
    PriceLevel lvl = level_with(100, {
        limit(1, Side::Sell, 100, 3),             // oldest
        limit(2, Side::Sell, 100, 4),
        limit(3, Side::Sell, 100, 5),             // newest
    });
    Order incoming = limit(9, Side::Buy, 100, 9); // 3 + 4 + 2 across orders 1,2,3
    std::vector<Trade> trades;

    match_at_level(incoming, lvl, trades);

    ASSERT_EQ(trades.size(), 3u);
    EXPECT_EQ(trades[0].sell_order_id, 1u);       // FIFO: oldest consumed first
    EXPECT_EQ(trades[0].quantity, 3);
    EXPECT_EQ(trades[1].sell_order_id, 2u);
    EXPECT_EQ(trades[1].quantity, 4);
    EXPECT_EQ(trades[2].sell_order_id, 3u);
    EXPECT_EQ(trades[2].quantity, 2);             // order 3 partially filled
    EXPECT_TRUE(incoming.is_filled());
    EXPECT_EQ(lvl.count(), 1u);
    EXPECT_EQ(lvl.front().id, 3u);
    EXPECT_EQ(lvl.front().quantity, 3);           // 5 - 2 left
}

TEST_F(MatchAtLevelTest, IncomingLargerThanWholeLevel_LeavesLeftover) {
    PriceLevel lvl = level_with(100, {
        limit(1, Side::Sell, 100, 3),
        limit(2, Side::Sell, 100, 4),
    });
    Order incoming = limit(9, Side::Buy, 100, 10); // only 7 available
    std::vector<Trade> trades;

    match_at_level(incoming, lvl, trades);

    ASSERT_EQ(trades.size(), 2u);
    EXPECT_EQ(incoming.quantity, 3);              // 10 - 7; rests on the book in the OrderBook layer
    EXPECT_FALSE(incoming.is_filled());
    EXPECT_TRUE(lvl.empty());
}

TEST_F(MatchAtLevelTest, NoCross_ProducesNoTrades_NoChange) {
    PriceLevel lvl = level_with(100, { limit(1, Side::Sell, 100, 5) });
    Order incoming = limit(2, Side::Buy, 99, 5);  // buy 99 < ask 100 -> no cross
    std::vector<Trade> trades;

    match_at_level(incoming, lvl, trades);

    EXPECT_TRUE(trades.empty());
    EXPECT_EQ(incoming.quantity, 5);              // untouched
    EXPECT_EQ(lvl.total_quantity(), 5);           // untouched
}

TEST_F(MatchAtLevelTest, IncomingSellHitsRestingBids_SymmetricDirection) {
    PriceLevel bids = level_with(100, { limit(1, Side::Buy, 100, 6) });
    Order incoming = limit(2, Side::Sell, 95, 4); // sell 95 <= bid 100 -> crosses
    std::vector<Trade> trades;

    match_at_level(incoming, bids, trades);

    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].buy_order_id, 1u);        // resting buyer
    EXPECT_EQ(trades[0].sell_order_id, 2u);       // incoming seller
    EXPECT_EQ(trades[0].price, 100);              // resting (bid) price
    EXPECT_EQ(trades[0].quantity, 4);
}
