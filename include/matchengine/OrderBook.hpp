#pragma once

#include <functional>
#include <map>
#include <optional>
#include <vector>

#include "Matching.hpp"
#include "PriceLevel.hpp"
#include "Types.hpp"

namespace matchengine {

// A two-sided limit order book with price-time priority.
//
// Each side is a price-sorted std::map of PriceLevels:
//   - bids: sorted DESCENDING (std::greater) so begin() == highest bid == best bid
//   - asks: sorted ASCENDING  (std::less)    so begin() == lowest  ask == best ask
// Reading the best price on either side is therefore O(1); inserting, finding,
// or erasing a level is O(log L) in the number of distinct price levels L.
//
// Header-only on purpose: the hot path (submit) is fully inlinable across
// translation units, which matters once we benchmark in Phase 3.
class OrderBook {
public:
    // Submit a LIMIT order. It is matched against the opposite side (best price
    // first, FIFO within a level); any unfilled remainder rests on the book.
    // Returns the trades generated, oldest fill first.
    //
    // Matching happens BEFORE resting, so the book is never left crossed.
    std::vector<Trade> submit_limit(Order incoming) {
        std::vector<Trade> trades;
        if (incoming.side == Side::Buy) {
            match(incoming, asks_, trades);          // a buy lifts the asks
            if (incoming.quantity > 0) {
                rest(incoming, bids_);
            }
        } else {
            match(incoming, bids_, trades);          // a sell hits the bids
            if (incoming.quantity > 0) {
                rest(incoming, asks_);
            }
        }
        return trades;
    }

    // --- Queries ------------------------------------------------------------

    std::optional<Price> best_bid() const {
        if (bids_.empty()) return std::nullopt;
        return bids_.begin()->first;                 // greatest price (greater<> order)
    }
    std::optional<Price> best_ask() const {
        if (asks_.empty()) return std::nullopt;
        return asks_.begin()->first;                 // least price (less<> order)
    }

    bool empty() const { return bids_.empty() && asks_.empty(); }

    // Read-only peek at a price level (nullptr if none) — handy for inspection
    // and tests without exposing the internal maps.
    const PriceLevel* level_at(Side side, Price price) const {
        if (side == Side::Buy) {
            auto it = bids_.find(price);
            return it == bids_.end() ? nullptr : &it->second;
        }
        auto it = asks_.find(price);
        return it == asks_.end() ? nullptr : &it->second;
    }

private:
    using Bids = std::map<Price, PriceLevel, std::greater<Price>>;  // best = highest
    using Asks = std::map<Price, PriceLevel, std::less<Price>>;     // best = lowest

    // Walk the opposite side best-price-first, matching at each crossing level
    // until the incoming order is exhausted or the best level no longer crosses.
    template <typename BookSide>
    static void match(Order& incoming, BookSide& opposite, std::vector<Trade>& trades) {
        while (incoming.quantity > 0 && !opposite.empty()) {
            auto best = opposite.begin();            // best price on the opposite side
            PriceLevel& level = best->second;
            if (!crosses(incoming.side, incoming.price, level.price())) {
                break;                               // best doesn't cross => none do; stop
            }
            match_at_level(incoming, level, trades);
            if (level.empty()) {
                opposite.erase(best);                // level fully consumed; drop it
            }
        }
    }

    // Rest a (partially filled or untouched) order on `side`, creating its price
    // level if it does not exist yet.
    template <typename BookSide>
    static void rest(const Order& order, BookSide& side) {
        auto it = side.try_emplace(order.price, order.price).first;  // find or create level
        it->second.add(order);
    }

    Bids bids_;
    Asks asks_;
};

} // namespace matchengine
