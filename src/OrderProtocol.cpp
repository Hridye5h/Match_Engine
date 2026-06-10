#include "matchengine/OrderProtocol.hpp"

#include <charconv>
#include <istream>
#include <string>

namespace matchengine {
namespace {

std::string_view trim(std::string_view s) {
    // Tolerate a UTF-8 BOM: Windows editors (and PowerShell pipes) often prepend
    // one, which would otherwise make the stream's first command "malformed".
    if (s.size() >= 3 && s[0] == '\xEF' && s[1] == '\xBB' && s[2] == '\xBF') {
        s.remove_prefix(3);
    }
    auto ws = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!s.empty() && ws(s.front())) s.remove_prefix(1);
    while (!s.empty() && ws(s.back()))  s.remove_suffix(1);
    return s;
}

// Split into comma-separated fields (views into the original line — no copies),
// trimming each field.
std::vector<std::string_view> split_fields(std::string_view s) {
    std::vector<std::string_view> out;
    std::size_t start = 0;
    while (true) {
        const std::size_t pos = s.find(',', start);
        if (pos == std::string_view::npos) {
            out.push_back(trim(s.substr(start)));
            break;
        }
        out.push_back(trim(s.substr(start, pos - start)));
        start = pos + 1;
    }
    return out;
}

template <typename Int>
bool parse_int(std::string_view s, Int& out) {
    if (s.empty()) return false;
    const char* begin = s.data();
    const char* end   = s.data() + s.size();
    const auto [ptr, ec] = std::from_chars(begin, end, out);
    return ec == std::errc() && ptr == end;          // fully consumed, no error
}

bool parse_side(std::string_view s, Side& out) {
    if (s == "B") { out = Side::Buy;  return true; }
    if (s == "S") { out = Side::Sell; return true; }
    return false;
}

} // namespace

std::optional<Command> parse_command(std::string_view line) {
    line = trim(line);
    if (line.empty() || line.front() == '#') {
        return std::nullopt;                          // blank line or comment
    }

    const std::vector<std::string_view> f = split_fields(line);
    const std::string_view verb = f[0];               // split always yields >= 1 field
    Command c;

    if (verb == "LIMIT") {
        if (f.size() != 5) return std::nullopt;
        c.type = CommandType::Limit;
        if (!parse_int(f[1], c.id))       return std::nullopt;
        if (!parse_side(f[2], c.side))    return std::nullopt;
        if (!parse_int(f[3], c.price))    return std::nullopt;
        if (!parse_int(f[4], c.quantity)) return std::nullopt;
        return c;
    }
    if (verb == "MARKET") {
        if (f.size() != 4) return std::nullopt;
        c.type = CommandType::Market;
        if (!parse_int(f[1], c.id))       return std::nullopt;
        if (!parse_side(f[2], c.side))    return std::nullopt;
        if (!parse_int(f[3], c.quantity)) return std::nullopt;
        return c;
    }
    if (verb == "CANCEL") {
        if (f.size() != 2) return std::nullopt;
        c.type = CommandType::Cancel;
        if (!parse_int(f[1], c.id)) return std::nullopt;
        return c;
    }
    if (verb == "MODIFY") {
        if (f.size() != 4) return std::nullopt;
        c.type = CommandType::Modify;
        if (!parse_int(f[1], c.id))       return std::nullopt;
        if (!parse_int(f[2], c.price))    return std::nullopt;
        if (!parse_int(f[3], c.quantity)) return std::nullopt;
        return c;
    }
    return std::nullopt;                               // unknown verb
}

void apply(OrderBook& book, const Command& cmd, std::vector<Trade>& out) {
    switch (cmd.type) {
        case CommandType::Limit: {
            Order o;
            o.id       = cmd.id;
            o.side     = cmd.side;
            o.type     = OrderType::Limit;
            o.price    = cmd.price;
            o.quantity = cmd.quantity;
            book.submit_limit(o, out);
            break;
        }
        case CommandType::Market: {
            const auto trades = book.submit_market(cmd.id, cmd.side, cmd.quantity);
            out.insert(out.end(), trades.begin(), trades.end());
            break;
        }
        case CommandType::Cancel:
            book.cancel(cmd.id);
            break;
        case CommandType::Modify: {
            const auto trades = book.modify(cmd.id, cmd.price, cmd.quantity);
            if (trades) out.insert(out.end(), trades->begin(), trades->end());
            break;
        }
    }
}

std::size_t replay(std::istream& in, OrderBook& book, std::vector<Trade>& out) {
    std::size_t applied = 0;
    std::string line;
    while (std::getline(in, line)) {
        if (const auto cmd = parse_command(line)) {
            apply(book, *cmd, out);
            ++applied;
        }
    }
    return applied;
}

} // namespace matchengine
