#pragma once

#include <cstddef>
#include <iterator>
#include <list>

#include "Order.hpp"

namespace matchengine {

// All resting orders at ONE price, held in strict time priority (FIFO):
// the earliest arrival is at the front, the newest at the back. The matcher
// consumes from the front; new resting orders append at the back. This FIFO
// ordering *is* the "time" half of price-time priority.
//
// Container = std::list (doubly-linked list). The defense:
//   - O(1) push_back (rest a new order) and O(1) pop_front (consume oldest).
//   - Iterators stay VALID across insertions/erasures elsewhere in the list.
//     That stable-iterator guarantee is what makes Phase 2's O(1) cancel
//     trivial: keep an unordered_map<OrderId, iterator> and erase() in O(1).
//   - Rejected std::deque/std::vector: contiguous and cache-friendlier, but
//     erasing a cancelled order from the middle is O(n) and invalidates
//     iterators — we'd lose O(1) cancel.
//   - Rejected intrusive-list + arena (for now): it removes std::list's
//     per-node heap allocation (the real perf win), but adds complexity with
//     zero correctness benefit. We make that swap as a *measured* upgrade in
//     Phase 3, so we get a clean before/after benchmark.
class PriceLevel {
public:
    using OrderList = std::list<Order>;
    using iterator  = OrderList::iterator;

    explicit PriceLevel(Price price) : price_(price) {}

    Price       price()          const noexcept { return price_; }
    bool        empty()          const noexcept { return orders_.empty(); }
    std::size_t count()          const noexcept { return orders_.size(); }
    Quantity    total_quantity() const noexcept { return total_qty_; }  // O(1) depth

    // Rest a new order at the back (newest in time). Returns an iterator to it
    // so the caller (Phase 2's id-map) can cancel it later in O(1).
    iterator add(const Order& order) {
        total_qty_ += order.quantity;
        orders_.push_back(order);
        return std::prev(orders_.end());
    }

    // The front (oldest) order: the next one eligible to match.
    // Precondition: !empty().
    Order&       front()       { return orders_.front(); }
    const Order& front() const { return orders_.front(); }

    // Partially fill the front order by `qty`.
    // Precondition: 0 < qty < front().quantity  (use pop_front for a full fill).
    void reduce_front(Quantity qty) noexcept {
        orders_.front().quantity -= qty;
        total_qty_               -= qty;
    }

    // Remove the front order (fully filled). Precondition: !empty().
    void pop_front() noexcept {
        total_qty_ -= orders_.front().quantity;
        orders_.pop_front();
    }

    // Remove an arbitrary order by iterator in O(1) — this is the cancel path.
    void remove(iterator it) noexcept {
        total_qty_ -= it->quantity;
        orders_.erase(it);
    }

private:
    Price     price_;
    Quantity  total_qty_ = 0;   // cached sum of remaining quantity (O(1) depth queries)
    OrderList orders_;          // FIFO: front = oldest, back = newest
};

} // namespace matchengine
