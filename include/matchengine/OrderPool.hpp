#pragma once

#include <cstddef>
#include <deque>

#include "Order.hpp"

namespace matchengine {

// An intrusive list node holding one resting Order. `prev`/`next` link it into a
// PriceLevel's FIFO list; while the node sits free in the pool, `next` doubles as
// the free-list link. Order stays a pure value type — the link pointers live here
// so the two concerns don't bleed together.
struct OrderNode {
    Order      order;
    OrderNode* prev = nullptr;
    OrderNode* next = nullptr;
};

// Object pool for OrderNodes: O(1) acquire/release with NO per-order heap
// allocation once the book reaches its working size.
//
//  - Backing store is a std::deque<OrderNode>. A deque grows in chunks and —
//    crucially — never invalidates pointers/references to existing elements, so
//    a node's address is stable for its whole life.
//  - Freed nodes are recycled through an intrusive free-list threaded on `next`,
//    so cancelling/filling an order and resting a new one just shuffles list
//    links — no allocator call on the hot path.
//
// This is what makes "zero per-order heap allocation on the hot path" literally
// true, and it tightens tail latency by removing malloc/free from matching.
class OrderPool {
public:
    OrderNode* acquire(const Order& o) {
        OrderNode* n;
        if (free_head_ != nullptr) {
            n = free_head_;
            free_head_ = n->next;            // unlink from the free-list (reuse a slot)
        } else {
            n = &storage_.emplace_back();    // grow (amortized; addresses stay stable)
        }
        n->order = o;
        n->prev  = nullptr;
        n->next  = nullptr;
        return n;
    }

    void release(OrderNode* n) noexcept {
        n->next    = free_head_;             // push the slot back onto the free-list
        free_head_ = n;
    }

    // Total nodes ever created == peak concurrent resting orders. Diagnostics only.
    std::size_t capacity() const noexcept { return storage_.size(); }

private:
    std::deque<OrderNode> storage_;          // owns node memory; stable addresses
    OrderNode*            free_head_ = nullptr;
};

} // namespace matchengine
