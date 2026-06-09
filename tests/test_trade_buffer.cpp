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

TEST(TradeBuffer, OutParamAppendsTrades) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Sell, 100, 5));

    std::vector<Trade> out;
    book.submit_limit(limit(2, Side::Buy, 100, 5), out);   // crosses the resting ask
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].price, 100);
    EXPECT_EQ(out[0].quantity, 5);
}

TEST(TradeBuffer, CallerClearsToGetPerSubmitTrades) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Sell, 100, 5));
    book.submit_limit(limit(2, Side::Sell, 101, 5));

    std::vector<Trade> out;
    book.submit_limit(limit(3, Side::Buy, 100, 5), out);   // 1 trade @100
    ASSERT_EQ(out.size(), 1u);

    out.clear();                                           // reuse the buffer
    book.submit_limit(limit(4, Side::Buy, 101, 5), out);   // 1 trade @101
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].price, 101);
}

TEST(TradeBuffer, WithoutClearTheBufferAccumulates) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Sell, 100, 5));
    book.submit_limit(limit(2, Side::Sell, 101, 5));

    std::vector<Trade> out;
    book.submit_limit(limit(3, Side::Buy, 100, 5), out);   // appends 1
    book.submit_limit(limit(4, Side::Buy, 101, 5), out);   // appends 1 more (no clear)
    EXPECT_EQ(out.size(), 2u);
}

TEST(TradeBuffer, ReturningOverloadStillWorks) {
    OrderBook book;
    book.submit_limit(limit(1, Side::Sell, 100, 5));

    auto trades = book.submit_limit(limit(2, Side::Buy, 100, 5));   // convenience overload
    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].quantity, 5);
}
