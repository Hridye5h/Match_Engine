#pragma once

#include <algorithm>
#include <cstddef>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <unordered_map>
#include <vector>

#include "Matching.hpp"
#include "OrderPool.hpp"
#include "PriceLevel.hpp"
#include "Types.hpp"

namespace matchengine {

// One aggregated price level in a depth / snapshot view.
struct DepthLevel {
    Price    price;
    Quantity quantity;   // total resting quantity at this price
};

// A point-in-time view of both sides, best level first.
struct BookSnapshot {
    std::vector<DepthLevel> bids;   // highest price first
    std::vector<DepthLevel> asks;   // lowest  price first
};

// A two-sided limit order book with price-time priority and O(1) cancel.
//
// Each side is a price-sorted std::map of PriceLevels:
//   - bids: DESCENDING (std::greater) so begin() == highest bid == best bid
//   - asks: ASCENDING  (std::less)    so begin() == lowest  ask == best ask
// Reading the best price is O(1); inserting/finding/erasing a level is O(log L).
//
// Resting orders live in `pool_` (an object pool); the levels just link the
// pooled nodes, so the hot path does no per-order heap allocation. An
// order_id -> location index gives O(1) cancel. Only RESTING orders are indexed.
class OrderBook {
public:
    OrderBook() = default;

    // Non-copyable / non-movable: price levels hold a pointer into pool_, so the
    // book must keep a stable address. (We never copy or move one in practice.)
    OrderBook(const OrderBook&)            = delete;
    OrderBook& operator=(const OrderBook&) = delete;

    // Submit a LIMIT order, APPENDING any resulting trades to `out`. The caller
    // owns and reuses the buffer, so this is the allocation-free hot-path API.
    // Match against the opposite side (best price first, FIFO within a level),
    // then rest any unfilled remainder. Matching happens before resting, so the
    // book is never left crossed.
    void submit_limit(Order incoming, std::vector<Trade>& out) {
        // When matching fully fills a resting order, drop it from the index so
        // a later cancel() of that id can't touch a removed node.
        auto on_resting_filled = [this](OrderId id) { index_.erase(id); };

        if (incoming.side == Side::Buy) {
            match(incoming, asks_, out, on_resting_filled);       // a buy lifts the asks
            if (incoming.quantity > 0) {
                rest_and_index(incoming, bids_);
            }
        } else {
            match(incoming, bids_, out, on_resting_filled);       // a sell hits the bids
            if (incoming.quantity > 0) {
                rest_and_index(incoming, asks_);
            }
        }
    }

    // Convenience overload: returns a fresh vector of trades. Allocates per call,
    // so prefer the out-parameter version on the hot path.
    std::vector<Trade> submit_limit(Order incoming) {
        std::vector<Trade> out;
        submit_limit(incoming, out);
        return out;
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
        loc.level->remove(loc.node);                         // O(1) unlink from the intrusive list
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

    // Immediate-Or-Cancel: match what is available right now, then CANCEL (never
    // rest) any remainder. It is a limit order that refuses to sit on the book.
    std::vector<Trade> submit_ioc(Order incoming) {
        std::vector<Trade> trades;
        auto on_resting_filled = [this](OrderId id) { index_.erase(id); };
        if (incoming.side == Side::Buy) {
            match(incoming, asks_, trades, on_resting_filled);
        } else {
            match(incoming, bids_, trades, on_resting_filled);
        }
        return trades;   // remainder is cancelled, not rested
    }

    // Fill-Or-Kill: execute ONLY if the order can be filled in full immediately;
    // otherwise do nothing at all. Returns the trades on success, or an empty
    // vector if the order was killed. The dry-run check never mutates the book —
    // which is sound precisely because the matching core is single-threaded, so
    // nothing can change between the check and the execution.
    std::vector<Trade> submit_fok(Order incoming) {
        if (!can_fully_fill(incoming)) {
            return {};                     // killed: no trades, book untouched
        }
        return submit_ioc(incoming);       // guaranteed full fill => no remainder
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

    // Top `max_levels` price levels on a side, best first, aggregated by price.
    // O(k) — each level's quantity is already cached in the PriceLevel.
    std::vector<DepthLevel> depth(Side side, std::size_t max_levels) const {
        return side == Side::Buy ? top_levels(bids_, max_levels)
                                 : top_levels(asks_, max_levels);
    }

    // A full both-sides snapshot (every level), best price first on each side.
    BookSnapshot snapshot() const {
        constexpr std::size_t all = std::numeric_limits<std::size_t>::max();
        return BookSnapshot{top_levels(bids_, all), top_levels(asks_, all)};
    }

private:
    using Bids = std::map<Price, PriceLevel, std::greater<Price>>;  // best = highest
    using Asks = std::map<Price, PriceLevel, std::less<Price>>;     // best = lowest

    // Where a resting order lives, for O(1) cancel. `level` is stable (std::map
    // never relocates an element while it stays in the map) and `node` is stable
    // (it lives in the pool until released), so both handles stay valid.
    struct Location {
        Side        side;
        Price       price;
        PriceLevel* level;
        OrderNode*  node;     // O(1) cancel handle into the level's intrusive list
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
    // node in the index for O(1) cancel.
    template <typename BookSide>
    void rest_and_index(const Order& order, BookSide& side_map) {
        auto level_it     = side_map.try_emplace(order.price, order.price, &pool_).first;
        PriceLevel& level = level_it->second;
        OrderNode* node   = level.add(order);
        index_[order.id]  = Location{order.side, order.price, &level, node};
    }

    // Collect up to `k` levels from a side map (which is already in best-first
    // order thanks to its comparator).
    template <typename BookSide>
    static std::vector<DepthLevel> top_levels(const BookSide& side, std::size_t k) {
        std::vector<DepthLevel> out;
        out.reserve(std::min(k, side.size()));
        for (const auto& [price, level] : side) {
            if (out.size() >= k) break;
            out.push_back(DepthLevel{price, level.total_quantity()});
        }
        return out;
    }

    // Dry run for FOK: can `incoming` be filled COMPLETELY against what currently
    // crosses? Walks crossing levels best-first, summing cached quantities. It
    // mutates nothing.
    bool can_fully_fill(const Order& incoming) const {
        return incoming.side == Side::Buy
            ? side_can_fill(asks_, incoming.side, incoming.price, incoming.quantity)
            : side_can_fill(bids_, incoming.side, incoming.price, incoming.quantity);
    }
    template <typename BookSide>
    static bool side_can_fill(const BookSide& opposite, Side side, Price price, Quantity needed) {
        for (const auto& [level_price, level] : opposite) {
            if (!crosses(side, price, level_price)) break;   // stop at first non-crossing level
            needed -= level.total_quantity();
            if (needed <= 0) return true;
        }
        return false;
    }

    OrderPool pool_;                                // backs every resting order; zero per-order malloc
    Bids bids_;
    Asks asks_;
    std::unordered_map<OrderId, Location> index_;   // order_id -> where it rests
};

} // namespace matchengine
