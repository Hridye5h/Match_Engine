#pragma once

#include "Types.hpp"

namespace matchengine {

// A single order — incoming or resting.
//
// In Phase 1 this is a plain value type. It grows only when a later phase needs
// it to: Phase 2 adds intrusive list pointers (for O(1) cancel) and Phase 3
// moves instances into an arena. We resist adding fields before they earn their
// place (YAGNI) — every byte here is touched on the hot path.
//
// `quantity` is the REMAINING quantity: it starts at the order size and is
// decremented as the order fills. We don't store the original size because
// nothing in Phase 1 needs it; add `original_quantity` later if/when reporting
// (e.g. fill ratios) requires it.
//
// Every field has a default initializer (NSDMI), so a default-constructed Order
// is never in an uninitialized/UB state.
struct Order {
    OrderId   id       = 0;
    Side      side     = Side::Buy;
    OrderType type     = OrderType::Limit;
    Price     price    = 0;             // limit price in ticks (ignored for Market orders)
    Quantity  quantity = 0;             // REMAINING quantity, decreases as it fills
    SeqNum    sequence = 0;             // arrival order == time priority

    // Fully filled when nothing remains.
    bool is_filled() const noexcept { return quantity == 0; }
};

} // namespace matchengine
