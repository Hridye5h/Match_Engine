#pragma once

#include <cstddef>
#include <iosfwd>
#include <optional>
#include <string_view>
#include <vector>

#include "OrderBook.hpp"
#include "Types.hpp"

namespace matchengine {

// A parsed instruction from the text order protocol.
enum class CommandType { Limit, Market, Cancel, Modify };

struct Command {
    CommandType type     = CommandType::Limit;
    OrderId     id       = 0;
    Side        side     = Side::Buy;   // Limit / Market
    Price       price    = 0;           // Limit / Modify
    Quantity    quantity = 0;           // Limit / Market / Modify
};

// Parse one line of the protocol. Returns std::nullopt for a blank line, a
// comment (`#...`), or any malformed input. Fields are comma-separated and
// surrounding whitespace is tolerated:
//
//   LIMIT,<id>,<B|S>,<price>,<qty>
//   MARKET,<id>,<B|S>,<qty>
//   CANCEL,<id>
//   MODIFY,<id>,<price>,<qty>
std::optional<Command> parse_command(std::string_view line);

// Apply a parsed command to `book`, appending any resulting trades to `out`.
void apply(OrderBook& book, const Command& cmd, std::vector<Trade>& out);

// Feed handler: read commands line-by-line from `in`, apply each to `book`, and
// append all trades to `out`. Returns the number of commands applied. Point `in`
// at a file (an order replay) or any std::istream.
std::size_t replay(std::istream& in, OrderBook& book, std::vector<Trade>& out);

} // namespace matchengine
