#pragma once

#include <cstddef>

#include "Order.hpp"
#include "OrderPool.hpp"

namespace matchengine {

// All resting orders at ONE price, in time priority (FIFO), held as an INTRUSIVE
// doubly-linked list of OrderNodes drawn from a shared OrderPool.
//
// Compared with the earlier std::list<Order> version:
//   - no per-order heap allocation — nodes come from the pool's free-list;
//   - the O(1) cancel handle is simply the node pointer (no iterator);
//   - nodes are recycled, so hot churn stays cache-warm.
//
// The level does NOT own node memory (the pool does). It owns the LINKAGE
// (head/tail) and asks the pool to acquire/release as orders rest and leave.
class PriceLevel {
public:
    PriceLevel(Price price, OrderPool* pool) : price_(price), pool_(pool) {}

    Price       price()          const noexcept { return price_; }
    bool        empty()          const noexcept { return head_ == nullptr; }
    std::size_t count()          const noexcept { return count_; }
    Quantity    total_quantity() const noexcept { return total_qty_; }

    // Acquire a node from the pool and append at the back (newest in time).
    // Returns the node so the id-index can keep an O(1) cancel handle.
    OrderNode* add(const Order& order) {
        OrderNode* n = pool_->acquire(order);
        n->prev = tail_;
        if (tail_ != nullptr) tail_->next = n;
        else                  head_ = n;
        tail_ = n;
        ++count_;
        total_qty_ += order.quantity;
        return n;
    }

    // The front (oldest) order: the next eligible to match. Precondition: !empty().
    Order&       front()       { return head_->order; }
    const Order& front() const { return head_->order; }

    // Partially fill the front order. Precondition: 0 < qty < front().quantity.
    void reduce_front(Quantity qty) noexcept {
        head_->order.quantity -= qty;
        total_qty_            -= qty;
    }

    // Remove the front order (fully filled) and return its node to the pool.
    void pop_front() {
        OrderNode* n = head_;
        unlink(n);
        pool_->release(n);
    }

    // Remove an arbitrary node in O(1) (the cancel path) and recycle it.
    void remove(OrderNode* n) {
        unlink(n);
        pool_->release(n);
    }

private:
    void unlink(OrderNode* n) noexcept {
        if (n->prev != nullptr) n->prev->next = n->next;
        else                    head_ = n->next;
        if (n->next != nullptr) n->next->prev = n->prev;
        else                    tail_ = n->prev;
        --count_;
        total_qty_ -= n->order.quantity;
    }

    Price       price_;
    OrderPool*  pool_;
    OrderNode*  head_      = nullptr;   // oldest order
    OrderNode*  tail_      = nullptr;   // newest order
    std::size_t count_     = 0;
    Quantity    total_qty_ = 0;         // cached sum of remaining qty (O(1) depth)
};

} // namespace matchengine
