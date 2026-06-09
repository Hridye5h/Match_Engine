#pragma once

#include <cassert>
#include <cstddef>
#include <limits>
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
// Price levels are stored in flat arrays indexed by tick (price - min_price), so
// locating the level for a price is O(1) array indexing rather than an O(log L)
// tree walk. The best bid/ask are tracked as running indices; when the best
// level empties we scan to the next non-empty level (usually one step). This
// trades the std::map's generality for speed within a BOUNDED price band — the
// classic ticked-array design used by latency-sensitive venues.
//
// Resting orders live in `pool_` (zero per-order heap allocation); an
// order_id -> location index gives O(1) cancel. Only RESTING orders are indexed.
class OrderBook {
public:
    // The book covers ticks [min_price, max_price]. Submitting a LIMIT order
    // whose price is outside the band is a precondition violation. The defaults
    // keep `OrderBook book;` valid for tests; real use passes the instrument's
    // actual price band (the benchmark does).
    explicit OrderBook(Price min_price = 0, Price max_price = 8191)
        : min_price_(min_price),
          band_(static_cast<std::size_t>(max_price - min_price + 1)) {
        bid_levels_.reserve(band_);
        ask_levels_.reserve(band_);
        for (std::size_t i = 0; i < band_; ++i) {
            const Price p = min_price_ + static_cast<Price>(i);
            bid_levels_.emplace_back(p, &pool_);   // every tick gets a (usually empty) level
            ask_levels_.emplace_back(p, &pool_);
        }
    }

    // Non-copyable / non-movable: levels hold a pointer into pool_, and Locations
    // hold tick indices into the level arrays, so the book must keep its address.
    OrderBook(const OrderBook&)            = delete;
    OrderBook& operator=(const OrderBook&) = delete;

    // Submit a LIMIT order, APPENDING any resulting trades to `out` (the caller
    // owns and reuses the buffer — the allocation-free hot-path API). Match, then
    // rest any remainder. Matching before resting keeps the book uncrossed.
    void submit_limit(Order incoming, std::vector<Trade>& out) {
        auto on_resting_filled = [this](OrderId id) { index_.erase(id); };
        if (incoming.side == Side::Buy) {
            match_buy(incoming, out, on_resting_filled);
        } else {
            match_sell(incoming, out, on_resting_filled);
        }
        if (incoming.quantity > 0) {
            rest(incoming);
        }
    }

    // Convenience overload: returns a fresh vector (allocates per call).
    std::vector<Trade> submit_limit(Order incoming) {
        std::vector<Trade> out;
        submit_limit(incoming, out);
        return out;
    }

    // Cancel a resting order by id. O(1) unlink; the only non-O(1) part is the
    // best-index re-scan when the BEST level empties (bounded by the band).
    bool cancel(OrderId id) {
        auto idx = index_.find(id);
        if (idx == index_.end()) {
            return false;
        }
        const Location loc = idx->second;
        if (loc.side == Side::Buy) {
            bid_levels_[loc.index].remove(loc.node);
            if (bid_levels_[loc.index].empty() && loc.index == best_bid_idx_) {
                rescan_best_bid();
            }
        } else {
            ask_levels_[loc.index].remove(loc.node);
            if (ask_levels_[loc.index].empty() && loc.index == best_ask_idx_) {
                rescan_best_ask();
            }
        }
        index_.erase(idx);
        return true;
    }

    // MARKET order: an infinitely-aggressive limit (±sentinel price) that sweeps
    // the opposite side and never rests. Reuses the same matching walk.
    std::vector<Trade> submit_market(OrderId id, Side side, Quantity qty) {
        std::vector<Trade> out;
        auto on_resting_filled = [this](OrderId oid) { index_.erase(oid); };
        Order incoming;
        incoming.id       = id;
        incoming.side     = side;
        incoming.type     = OrderType::Market;
        incoming.quantity = qty;
        incoming.price    = (side == Side::Buy) ? std::numeric_limits<Price>::max()
                                                : std::numeric_limits<Price>::min();
        if (side == Side::Buy) {
            match_buy(incoming, out, on_resting_filled);
        } else {
            match_sell(incoming, out, on_resting_filled);
        }
        return out;   // any remainder is discarded — markets don't rest
    }

    // MODIFY (cancel-replace): forfeits time priority by re-entering at the back.
    std::optional<std::vector<Trade>> modify(OrderId id, Price new_price, Quantity new_qty) {
        auto idx = index_.find(id);
        if (idx == index_.end()) {
            return std::nullopt;
        }
        const Side side = idx->second.side;
        cancel(id);

        Order replacement;
        replacement.id       = id;
        replacement.side     = side;
        replacement.type     = OrderType::Limit;
        replacement.price    = new_price;
        replacement.quantity = new_qty;
        return submit_limit(replacement);
    }

    // IOC: match what's available now, never rest the remainder.
    std::vector<Trade> submit_ioc(Order incoming) {
        std::vector<Trade> out;
        auto on_resting_filled = [this](OrderId id) { index_.erase(id); };
        if (incoming.side == Side::Buy) {
            match_buy(incoming, out, on_resting_filled);
        } else {
            match_sell(incoming, out, on_resting_filled);
        }
        return out;
    }

    // FOK: execute only if fully fillable right now (non-mutating dry-run first).
    std::vector<Trade> submit_fok(Order incoming) {
        if (!can_fully_fill(incoming)) {
            return {};
        }
        return submit_ioc(incoming);
    }

    // --- Queries ------------------------------------------------------------

    std::optional<Price> best_bid() const {
        return best_bid_idx_ == NONE ? std::nullopt
                                     : std::optional<Price>(price_at(best_bid_idx_));
    }
    std::optional<Price> best_ask() const {
        return best_ask_idx_ == NONE ? std::nullopt
                                     : std::optional<Price>(price_at(best_ask_idx_));
    }
    bool empty() const { return best_bid_idx_ == NONE && best_ask_idx_ == NONE; }

    std::size_t resting_order_count() const { return index_.size(); }

    // Read-only peek at a price level (nullptr if out of band or empty).
    const PriceLevel* level_at(Side side, Price price) const {
        if (price < min_price_ || price > price_at(band_ - 1)) {
            return nullptr;
        }
        const PriceLevel& lvl = (side == Side::Buy) ? bid_levels_[index_of(price)]
                                                    : ask_levels_[index_of(price)];
        return lvl.empty() ? nullptr : &lvl;
    }

    // Top `max_levels` price levels on a side, best first.
    std::vector<DepthLevel> depth(Side side, std::size_t max_levels) const {
        std::vector<DepthLevel> out;
        if (side == Side::Buy) {
            if (best_bid_idx_ == NONE) return out;
            for (std::size_t j = best_bid_idx_ + 1; j-- > 0; ) {        // best (high) -> low
                if (out.size() >= max_levels) break;
                const PriceLevel& lvl = bid_levels_[j];
                if (!lvl.empty()) out.push_back(DepthLevel{lvl.price(), lvl.total_quantity()});
            }
        } else {
            if (best_ask_idx_ == NONE) return out;
            for (std::size_t j = best_ask_idx_; j < band_; ++j) {       // best (low) -> high
                if (out.size() >= max_levels) break;
                const PriceLevel& lvl = ask_levels_[j];
                if (!lvl.empty()) out.push_back(DepthLevel{lvl.price(), lvl.total_quantity()});
            }
        }
        return out;
    }

    BookSnapshot snapshot() const {
        constexpr std::size_t all = std::numeric_limits<std::size_t>::max();
        return BookSnapshot{depth(Side::Buy, all), depth(Side::Sell, all)};
    }

private:
    static constexpr std::size_t NONE = std::numeric_limits<std::size_t>::max();

    // Where a resting order lives, for O(1) cancel: which side, which tick index,
    // and the node handle into that level's intrusive list.
    struct Location {
        Side        side;
        std::size_t index;
        OrderNode*  node;
    };

    std::size_t index_of(Price price) const {
        assert(price >= min_price_ && price <= price_at(band_ - 1) && "price outside book band");
        return static_cast<std::size_t>(price - min_price_);
    }
    Price price_at(std::size_t index) const { return min_price_ + static_cast<Price>(index); }

    // A buy sweeps asks from the best (lowest) price upward while they cross.
    template <typename OnFilled>
    void match_buy(Order& incoming, std::vector<Trade>& out, OnFilled on_resting_filled) {
        while (incoming.quantity > 0 && best_ask_idx_ != NONE) {
            PriceLevel& level = ask_levels_[best_ask_idx_];
            if (!crosses(Side::Buy, incoming.price, level.price())) break;
            match_at_level(incoming, level, out, on_resting_filled);
            if (level.empty()) rescan_best_ask();
        }
    }

    // A sell sweeps bids from the best (highest) price downward while they cross.
    template <typename OnFilled>
    void match_sell(Order& incoming, std::vector<Trade>& out, OnFilled on_resting_filled) {
        while (incoming.quantity > 0 && best_bid_idx_ != NONE) {
            PriceLevel& level = bid_levels_[best_bid_idx_];
            if (!crosses(Side::Sell, incoming.price, level.price())) break;
            match_at_level(incoming, level, out, on_resting_filled);
            if (level.empty()) rescan_best_bid();
        }
    }

    // Rest an order in its tick's level and update the best index + id-index.
    void rest(const Order& order) {
        const std::size_t i = index_of(order.price);
        if (order.side == Side::Buy) {
            OrderNode* node = bid_levels_[i].add(order);
            if (best_bid_idx_ == NONE || i > best_bid_idx_) best_bid_idx_ = i;
            index_[order.id] = Location{Side::Buy, i, node};
        } else {
            OrderNode* node = ask_levels_[i].add(order);
            if (best_ask_idx_ == NONE || i < best_ask_idx_) best_ask_idx_ = i;
            index_[order.id] = Location{Side::Sell, i, node};
        }
    }

    // Best bid just emptied: scan toward lower prices for the next non-empty bid.
    void rescan_best_bid() {
        std::size_t j = best_bid_idx_;
        while (j > 0) {
            --j;
            if (!bid_levels_[j].empty()) { best_bid_idx_ = j; return; }
        }
        best_bid_idx_ = NONE;
    }

    // Best ask just emptied: scan toward higher prices for the next non-empty ask.
    void rescan_best_ask() {
        for (std::size_t j = best_ask_idx_ + 1; j < band_; ++j) {
            if (!ask_levels_[j].empty()) { best_ask_idx_ = j; return; }
        }
        best_ask_idx_ = NONE;
    }

    // FOK dry-run: can `incoming` be filled completely against what crosses now?
    bool can_fully_fill(const Order& incoming) const {
        Quantity needed = incoming.quantity;
        if (incoming.side == Side::Buy) {
            if (best_ask_idx_ == NONE) return false;
            for (std::size_t j = best_ask_idx_; j < band_; ++j) {
                const PriceLevel& lvl = ask_levels_[j];
                if (lvl.empty()) continue;
                if (!crosses(Side::Buy, incoming.price, lvl.price())) break;
                needed -= lvl.total_quantity();
                if (needed <= 0) return true;
            }
        } else {
            if (best_bid_idx_ == NONE) return false;
            for (std::size_t j = best_bid_idx_ + 1; j-- > 0; ) {
                const PriceLevel& lvl = bid_levels_[j];
                if (lvl.empty()) continue;
                if (!crosses(Side::Sell, incoming.price, lvl.price())) break;
                needed -= lvl.total_quantity();
                if (needed <= 0) return true;
            }
        }
        return false;
    }

    Price       min_price_;
    std::size_t band_;
    OrderPool   pool_;                       // declared before the level arrays (they take &pool_)
    std::vector<PriceLevel> bid_levels_;     // index = price - min_price_
    std::vector<PriceLevel> ask_levels_;
    std::size_t best_bid_idx_ = NONE;        // highest non-empty bid index
    std::size_t best_ask_idx_ = NONE;        // lowest  non-empty ask index
    std::unordered_map<OrderId, Location> index_;
};

} // namespace matchengine
