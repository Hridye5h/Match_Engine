#pragma once

#include <algorithm>
#include <vector>

#include "PriceLevel.hpp"
#include "Types.hpp"

namespace matchengine {

// Does an incoming order cross a resting order at `resting_price`?
//   - incoming BUY  crosses a resting ASK  when ask <= buy_limit
//   - incoming SELL crosses a resting BID  when bid >= sell_limit
// (Limit orders only for now; Market orders — which cross any price — arrive in
// Phase 2.)
inline bool crosses(Side incoming_side, Price incoming_price, Price resting_price) noexcept {
    return incoming_side == Side::Buy ? (resting_price <= incoming_price)
                                      : (resting_price >= incoming_price);
}

// Match an incoming order against ONE price level holding resting orders on the
// OPPOSITE side, consuming from the front (oldest first == time priority).
// Appends one Trade per fill to `trades`, and mutates both `incoming.quantity`
// and the level as orders fill.
//
// Returns when the incoming order is exhausted or the level is emptied. If the
// price does not cross, it is a no-op. Any unfilled remainder of `incoming` is
// left in `incoming.quantity` — resting that remainder on the book is the
// engine's job in Phase 2 (there is no book to rest it in yet).
//
// Trades execute at the RESTING order's price (level.price()) — see the
// execution-price rule. Trade.sequence is left 0 here; the engine stamps a
// global sequence number when it owns the event stream (Phase 2).
inline void match_at_level(Order& incoming, PriceLevel& level,
                           std::vector<Trade>& trades) {
    if (level.empty() || !crosses(incoming.side, incoming.price, level.price())) {
        return;
    }

    while (incoming.quantity > 0 && !level.empty()) {
        const Order& resting = level.front();           // oldest resting order
        const Quantity fill   = std::min(incoming.quantity, resting.quantity);

        Trade t;
        t.price    = level.price();                     // execute at the resting price
        t.quantity = fill;
        if (incoming.side == Side::Buy) {
            t.buy_order_id  = incoming.id;
            t.sell_order_id = resting.id;
        } else {
            t.buy_order_id  = resting.id;
            t.sell_order_id = incoming.id;
        }
        trades.push_back(t);

        incoming.quantity -= fill;
        if (fill == resting.quantity) {
            level.pop_front();                          // resting fully filled
        } else {
            level.reduce_front(fill);                   // resting partially filled, stays
        }
    }
}

} // namespace matchengine
