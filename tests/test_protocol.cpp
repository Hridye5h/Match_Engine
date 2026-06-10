#include <gtest/gtest.h>

#include <sstream>
#include <vector>

#include <matchengine/OrderProtocol.hpp>

using namespace matchengine;

TEST(Protocol, ParsesLimit) {
    auto c = parse_command("LIMIT,1,B,100,5");
    ASSERT_TRUE(c.has_value());
    EXPECT_EQ(c->type, CommandType::Limit);
    EXPECT_EQ(c->id, 1u);
    EXPECT_EQ(c->side, Side::Buy);
    EXPECT_EQ(c->price, 100);
    EXPECT_EQ(c->quantity, 5);
}

TEST(Protocol, ParsesMarketCancelModify) {
    auto m = parse_command("MARKET,7,S,3");
    ASSERT_TRUE(m.has_value());
    EXPECT_EQ(m->type, CommandType::Market);
    EXPECT_EQ(m->side, Side::Sell);
    EXPECT_EQ(m->quantity, 3);

    auto c = parse_command("CANCEL,7");
    ASSERT_TRUE(c.has_value());
    EXPECT_EQ(c->type, CommandType::Cancel);
    EXPECT_EQ(c->id, 7u);

    auto x = parse_command("MODIFY,7,101,9");
    ASSERT_TRUE(x.has_value());
    EXPECT_EQ(x->type, CommandType::Modify);
    EXPECT_EQ(x->price, 101);
    EXPECT_EQ(x->quantity, 9);
}

TEST(Protocol, IgnoresBlankAndComments) {
    EXPECT_FALSE(parse_command("").has_value());
    EXPECT_FALSE(parse_command("    ").has_value());
    EXPECT_FALSE(parse_command("# resting orders below").has_value());
}

TEST(Protocol, RejectsMalformed) {
    EXPECT_FALSE(parse_command("LIMIT,1,B,100").has_value());      // too few fields
    EXPECT_FALSE(parse_command("LIMIT,1,X,100,5").has_value());    // bad side
    EXPECT_FALSE(parse_command("LIMIT,abc,B,100,5").has_value());  // non-numeric id
    EXPECT_FALSE(parse_command("LIMIT,1,B,1x0,5").has_value());    // non-numeric price
    EXPECT_FALSE(parse_command("FOO,1,B,100,5").has_value());      // unknown verb
}

TEST(Protocol, ToleratesUtf8BomOnFirstLine) {
    // Windows editors (and PowerShell pipes) often prepend a UTF-8 BOM; the
    // stream's first command must still parse.
    auto c = parse_command("\xEF\xBB\xBF" "LIMIT,1,B,100,5");
    ASSERT_TRUE(c.has_value());
    EXPECT_EQ(c->type, CommandType::Limit);
    EXPECT_EQ(c->price, 100);
}

TEST(Protocol, ToleratesSurroundingWhitespace) {
    auto c = parse_command("  LIMIT , 1 , B , 100 , 5  ");
    ASSERT_TRUE(c.has_value());
    EXPECT_EQ(c->price, 100);
    EXPECT_EQ(c->quantity, 5);
}

TEST(Protocol, ReplayAppliesAScriptEndToEnd) {
    OrderBook book;
    std::vector<Trade> trades;
    std::istringstream script(
        "# two resting asks\n"
        "LIMIT,1,S,100,5\n"
        "LIMIT,2,S,101,5\n"
        "\n"
        "# a crossing buy sweeps 100 then part of 101\n"
        "LIMIT,3,B,101,7\n");

    const std::size_t applied = replay(script, book, trades);

    EXPECT_EQ(applied, 3u);                       // comments/blank lines not counted
    ASSERT_EQ(trades.size(), 2u);
    EXPECT_EQ(trades[0].price, 100);
    EXPECT_EQ(trades[0].quantity, 5);
    EXPECT_EQ(trades[1].price, 101);
    EXPECT_EQ(trades[1].quantity, 2);
    EXPECT_FALSE(book.best_bid().has_value());    // the buy fully filled, nothing rests
    ASSERT_TRUE(book.best_ask().has_value());
    EXPECT_EQ(book.best_ask().value(), 101);      // 3 of order 2 remains
    EXPECT_EQ(book.level_at(Side::Sell, 101)->total_quantity(), 3);
}

TEST(Protocol, ReplayHandlesCancelAndModify) {
    OrderBook book;
    std::vector<Trade> trades;
    std::istringstream script(
        "LIMIT,1,B,100,5\n"
        "MODIFY,1,101,5\n"     // move the bid up to 101
        "CANCEL,1\n");         // then cancel it

    replay(script, book, trades);

    EXPECT_TRUE(trades.empty());                  // nothing ever crossed
    EXPECT_TRUE(book.empty());
    EXPECT_EQ(book.resting_order_count(), 0u);
}
