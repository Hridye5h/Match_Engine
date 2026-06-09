#pragma once

#include <cstdint>

namespace matchengine {

// ---------------------------------------------------------------------------
// Core scalar types.
//
// Prices are integers in TICKS (the smallest price increment), never floating
// point. Three reasons, all of which you should be ready to defend:
//   1. Exactness  — 0.1 + 0.2 != 0.3 in IEEE-754 double; money math must be exact.
//   2. Determinism — integer comparisons are exact and bit-for-bit reproducible.
//   3. Speed       — integer compare/add is cheaper than floating point.
// A "tick" is the venue's minimum price step; scale however you like (e.g. if a
// tick is $0.01, store $123.45 as 12345).
// ---------------------------------------------------------------------------
using Price    = std::int64_t;   // price in ticks
using Quantity = std::int64_t;   // SIGNED on purpose: lets us assert(remaining >= 0)
                                 // and detect over-fills; unsigned would underflow
                                 // to a huge value and silently hide the bug.
using OrderId  = std::uint64_t;  // unique order identifier
using SeqNum   = std::uint64_t;  // monotonic sequence number == deterministic "time"

// Buy or sell. uint8_t keeps the enclosing Order struct compact (cache-friendly).
enum class Side : std::uint8_t {
    Buy,
    Sell,
};

// The kind of a *resting/incoming* order. Note: Cancel and Modify are engine
// OPERATIONS (separate API calls in Phase 2), not order types, so they are
// deliberately absent here.
enum class OrderType : std::uint8_t {
    Limit,
    Market,
};

// A Trade (execution) is emitted whenever an incoming order matches a resting
// one. The execution PRICE is the resting (passive) order's price — price
// improvement always goes to the aggressor. That rule lives in the matcher
// (Phase 1, next step); we just carry the value here.
struct Trade {
    OrderId  buy_order_id  = 0;
    OrderId  sell_order_id = 0;
    Price    price         = 0;
    Quantity quantity      = 0;
    SeqNum   sequence      = 0;  // when it happened, for deterministic ordering
};

} // namespace matchengine
