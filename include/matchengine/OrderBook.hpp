#pragma once

#include <cstddef>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <unordered_map>
#include <vector>

#include "Matching.hpp"
#include "PriceLevel.hpp"
#include "Types.hpp"

namespace matchengine {

// A two-sided limit order book with price-time priority and O(1) cancel.
//
// Each side is a price-sorted std::map of PriceLevels:
//   - bids: DESCENDING (std::greater) so begin() == highest bid == best bid
//   - asks: ASCENDING  (std::less)    so begin() == lowest  ask == best ask
// Reading the best price is O(1); inserting/finding/erasing a level is O(log L).
//
// An order_id -> location index lets us cancel a resting order without searching
// the book. Only RESTING orders are indexed; a fully-matched incoming order
// never rests, so it is never indexed.
class OrderBook {
public:
    // Submit a LIMIT order: match against the opposite side (best price first,
    // FIFO within a level), then rest any unfilled remainder. Matching happens
    // before resting, so the book is never left crossed. Returns the trades.
    std::vector<Trade> submit_limit(Order incoming) {
        std::vector<Trade> trades;

        // When matching fully fills a resting order, drop it from the index so
        // a later cancel() of that id can't touch a removed node.
        auto on_resting_filled = [this](OrderId id) { index_.erase(id); };

        if (incoming.side == Side::Buy) {
            match(incoming, asks_, trades, on_resting_filled);    // a buy lifts the asks
            if (incoming.quantity > 0) {
                rest_and_index(incoming, bids_);
            }
        } else {
            match(incoming, bids_, trades, on_resting_filled);    // a sell hits the bids
            if (incoming.quantity > 0) {
                rest_and_index(incoming, asks_);
            }
        }
        return trades;
    }

    // Cancel a resting order by id. Returns true if it was found and removed;
    // false if the id is unknown (never rested, already filled, or already
    // cancelled). O(1) to unlink; O(log L) only when the price level empties.
    bool cancel(OrderId id) {
        auto idx = index_.find(id);
        if (idx == index_.end()) {
            return false;
        }
        const Location loc = idx->second;
        loc.level->remove(loc.it);                           // O(1) unlink from the FIFO list
        if (loc.level->empty()) {                            // removed the last order here
            if (loc.side == Side::Buy) bids_.erase(loc.price);
            else                       asks_.erase(loc.price);
        }
        index_.erase(idx);
        return true;
    }

    // Submit a MARKET order: cross at ANY price, sweeping the opposite side
    // best-first until filled or the book is empty. A market order NEVER rests —
    // any unfilled remainder is discarded. Returns the trades.
    //
    // A market order is just an infinitely-aggressive limit order, so we reuse
    // the same matching walk with a sentinel price and skip the resting step.
    std::vector<Trade> submit_market(OrderId id, Side side, Quantity qty) {
        std::vector<Trade> trades;
        auto on_resting_filled = [this](OrderId oid) { index_.erase(oid); };

        Order incoming;
        incoming.id       = id;
        incoming.side     = side;
        incoming.type     = OrderType::Market;
        incoming.quantity = qty;
        incoming.price    = (side == Side::Buy) ? std::numeric_limits<Price>::max()
                                                : std::numeric_limits<Price>::min();
        if (side == Side::Buy) {
            match(incoming, asks_, trades, on_resting_filled);
        } else {
            match(incoming, bids_, trades, on_resting_filled);
        }
        return trades;   // leftover (if any) is intentionally dropped — markets don't rest
    }

    // Modify (cancel-replace) a resting order: cancel it, then re-submit a fresh
    // limit at the new price/quantity. Returns the trades from the replacement,
    // or std::nullopt if `id` is not currently a resting order.
    //
    // Priority: the replacement re-enters at the BACK of its (possibly new) price
    // level, so a modify FORFEITS time priority. That is deliberate exchange
    // behavior — otherwise you could amend your way to the front of the queue.
    std::optional<std::vector<Trade>> modify(OrderId id, Price new_price, Quantity new_qty) {
        auto idx = index_.find(id);
        if (idx == index_.end()) {
            return std::nullopt;
        }
        const Side side = idx->second.side;   // a modify keeps the side; only price/qty change
        cancel(id);

        Order replacement;
        replacement.id       = id;
        replacement.side     = side;
        replacement.type     = OrderType::Limit;
        replacement.price    = new_price;
        replacement.quantity = new_qty;
        return submit_limit(replacement);
    }

    // --- Queries ------------------------------------------------------------

    std::optional<Price> best_bid() const {
        if (bids_.empty()) return std::nullopt;
        return bids_.begin()->first;
    }
    std::optional<Price> best_ask() const {
        if (asks_.empty()) return std::nullopt;
        return asks_.begin()->first;
    }
    bool empty() const { return bids_.empty() && asks_.empty(); }

    // Number of resting orders currently on the book (== index size). O(1).
    std::size_t resting_order_count() const { return index_.size(); }

    // Read-only peek at a price level (nullptr if none) for inspection / tests.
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

    // Where a resting order lives, for O(1) cancel. Both handles are stable:
    // std::map never relocates an element while it stays in the map (so level
    // stays valid), and a std::list iterator stays valid until its own element
    // is erased (so it stays valid).
    struct Location {
        Side                 side;
        Price                price;
        PriceLevel*          level;
        PriceLevel::iterator it;
    };

    // Walk the opposite side best-price-first, matching at each crossing level
    // until the incoming order is exhausted or the best level no longer crosses.
    template <typename BookSide, typename OnFilled>
    static void match(Order& incoming, BookSide& opposite,
                      std::vector<Trade>& trades, OnFilled on_resting_filled) {
        while (incoming.quantity > 0 && !opposite.empty()) {
            auto best = opposite.begin();                // best price on the opposite side
            PriceLevel& level = best->second;
            if (!crosses(incoming.side, incoming.price, level.price())) {
                break;                                   // best doesn't cross => none do
            }
            match_at_level(incoming, level, trades, on_resting_filled);
            if (level.empty()) {
                opposite.erase(best);                    // level fully consumed; drop it
            }
        }
    }

    // Rest an order on `side_map` (creating its level if needed) and record its
    // location in the index for O(1) cancel.
    template <typename BookSide>
    void rest_and_index(const Order& order, BookSide& side_map) {
        auto level_it     = side_map.try_emplace(order.price, order.price).first;
        PriceLevel& level = level_it->second;
        auto order_it     = level.add(order);
        index_[order.id]  = Location{order.side, order.price, &level, order_it};
    }

    Bids bids_;
    Asks asks_;
    std::unordered_map<OrderId, Location> index_;   // order_id -> where it rests
};

} // namespace matchengine
