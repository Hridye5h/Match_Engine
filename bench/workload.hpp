#pragma once

#include <cstddef>
#include <random>
#include <vector>

#include <matchengine/Order.hpp>
#include <matchengine/Types.hpp>

namespace bench {

// Generate a deterministic stream of limit orders: random side, prices uniform
// across [lo, hi] ticks, quantities 1..100. Fixed PRNG seed so before/after runs
// (and the single-thread vs pipeline harnesses) use the identical stream.
inline std::vector<matchengine::Order>
make_orders(std::size_t n, matchengine::Price lo, matchengine::Price hi) {
    using namespace matchengine;

    std::mt19937_64 rng(42);
    std::uniform_int_distribution<int>      side_d(0, 1);
    std::uniform_int_distribution<Price>    price_d(lo, hi);
    std::uniform_int_distribution<Quantity> qty_d(1, 100);

    std::vector<Order> orders;
    orders.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        Order o;
        o.id       = static_cast<OrderId>(i + 1);
        o.side     = side_d(rng) ? Side::Buy : Side::Sell;
        o.type     = OrderType::Limit;
        o.price    = price_d(rng);
        o.quantity = qty_d(rng);
        o.sequence = i + 1;
        orders.push_back(o);
    }
    return orders;
}

} // namespace bench
