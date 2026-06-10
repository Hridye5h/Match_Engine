// match_cli — a runnable prototype of the matching engine.
//
//   match_cli <file>    replay an order script: print every trade + final book
//   match_cli           interactive: type protocol commands, watch the book
//
// Protocol lines (see include/matchengine/OrderProtocol.hpp):
//   LIMIT,<id>,<B|S>,<price>,<qty>
//   MARKET,<id>,<B|S>,<qty>
//   CANCEL,<id>
//   MODIFY,<id>,<price>,<qty>
// Extra CLI commands: BOOK (print depth), HELP, QUIT. '#' starts a comment.
//
// The engine treats an out-of-band price as a precondition violation (an assert,
// compiled out in Release builds), so the CLI validates prices here at the input
// boundary — the right place for user-facing validation.

#include <cstddef>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#include <matchengine/OrderBook.hpp>
#include <matchengine/OrderProtocol.hpp>

#ifdef _WIN32
#include <io.h>
#define ME_STDIN_IS_TTY (_isatty(_fileno(stdin)) != 0)
#else
#include <unistd.h>
#define ME_STDIN_IS_TTY (isatty(fileno(stdin)) != 0)
#endif

using namespace matchengine;

namespace {

// The CLI book's price band. Wide enough for realistic demo prices; the CLI
// rejects anything outside it before the engine ever sees the order.
constexpr Price kMinPrice = 0;
constexpr Price kMaxPrice = 100'000;

std::string_view trim(std::string_view s) {
    // Strip a UTF-8 BOM so BOM'd files / piped input don't break the first line.
    if (s.size() >= 3 && s[0] == '\xEF' && s[1] == '\xBB' && s[2] == '\xBF') {
        s.remove_prefix(3);
    }
    auto ws = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!s.empty() && ws(s.front())) s.remove_prefix(1);
    while (!s.empty() && ws(s.back()))  s.remove_suffix(1);
    return s;
}

void print_help() {
    std::cout <<
        "  commands:\n"
        "    LIMIT,<id>,<B|S>,<price>,<qty>   submit a limit order\n"
        "    MARKET,<id>,<B|S>,<qty>          submit a market order\n"
        "    CANCEL,<id>                      cancel a resting order\n"
        "    MODIFY,<id>,<price>,<qty>        cancel-replace (forfeits queue position)\n"
        "    BOOK                             print the top of the book\n"
        "    HELP                             this text\n"
        "    QUIT                             exit\n"
        "  notes: prices are integer ticks in [" << kMinPrice << ", " << kMaxPrice << "];\n"
        "         order ids must be unique; '#' starts a comment.\n";
}

void print_trade(const Trade& t) {
    std::cout << "  TRADE  " << t.quantity << " @ " << t.price
              << "   (buy #" << t.buy_order_id << " / sell #" << t.sell_order_id << ")\n";
}

void print_book(const OrderBook& book, std::size_t levels = 5) {
    const auto bids = book.depth(Side::Buy, levels);
    const auto asks = book.depth(Side::Sell, levels);

    std::cout << "  ------ book (top " << levels << ") ------\n";
    if (bids.empty() && asks.empty()) {
        std::cout << "  (empty)\n";
        return;
    }
    std::cout << "  " << std::setw(14) << "BID" << "  |  " << std::left
              << std::setw(14) << "ASK" << std::right << '\n';
    const std::size_t rows = bids.size() > asks.size() ? bids.size() : asks.size();
    for (std::size_t i = 0; i < rows; ++i) {
        std::string bid = i < bids.size()
            ? std::to_string(bids[i].quantity) + " @ " + std::to_string(bids[i].price)
            : "";
        std::string ask = i < asks.size()
            ? std::to_string(asks[i].price) + " @ " + std::to_string(asks[i].quantity)
            : "";
        std::cout << "  " << std::setw(14) << bid << "  |  " << std::left
                  << std::setw(14) << ask << std::right << '\n';
    }
    const auto bb = book.best_bid();
    const auto ba = book.best_ask();
    std::cout << "  BBO: " << (bb ? std::to_string(*bb) : "-")
              << " / "     << (ba ? std::to_string(*ba) : "-");
    if (bb && ba) std::cout << "   (spread " << (*ba - *bb) << ")";
    std::cout << '\n';
}

// Apply one protocol line. Returns false only for QUIT.
bool handle_line(std::string_view raw, OrderBook& book, std::vector<Trade>& buf,
                 std::size_t& applied, std::size_t& trades_total) {
    const std::string_view line = trim(raw);
    if (line.empty() || line.front() == '#') return true;

    if (line == "QUIT" || line == "EXIT") return false;
    if (line == "HELP") { print_help();      return true; }
    if (line == "BOOK") { print_book(book);  return true; }

    const auto cmd = parse_command(line);
    if (!cmd) {
        std::cout << "  ! malformed command (type HELP for syntax)\n";
        return true;
    }
    if ((cmd->type == CommandType::Limit || cmd->type == CommandType::Modify) &&
        (cmd->price < kMinPrice || cmd->price > kMaxPrice)) {
        std::cout << "  ! price " << cmd->price << " outside band ["
                  << kMinPrice << ", " << kMaxPrice << "]\n";
        return true;
    }

    buf.clear();
    switch (cmd->type) {
        case CommandType::Limit: {
            Order o;
            o.id       = cmd->id;
            o.side     = cmd->side;
            o.type     = OrderType::Limit;
            o.price    = cmd->price;
            o.quantity = cmd->quantity;
            book.submit_limit(o, buf);
            Quantity filled = 0;
            for (const Trade& t : buf) { print_trade(t); filled += t.quantity; }
            if (filled < cmd->quantity) {
                std::cout << "  rests  " << (cmd->quantity - filled) << " @ "
                          << cmd->price << "  (order #" << cmd->id << ")\n";
            }
            break;
        }
        case CommandType::Market: {
            const auto trades = book.submit_market(cmd->id, cmd->side, cmd->quantity);
            Quantity filled = 0;
            for (const Trade& t : trades) { print_trade(t); filled += t.quantity; }
            buf.assign(trades.begin(), trades.end());
            if (filled < cmd->quantity) {
                std::cout << "  unfilled " << (cmd->quantity - filled)
                          << " discarded (market orders never rest)\n";
            }
            break;
        }
        case CommandType::Cancel:
            std::cout << (book.cancel(cmd->id) ? "  cancelled #" : "  ! no such order #")
                      << cmd->id << '\n';
            break;
        case CommandType::Modify: {
            const auto trades = book.modify(cmd->id, cmd->price, cmd->quantity);
            if (!trades) {
                std::cout << "  ! no such order #" << cmd->id << '\n';
                break;
            }
            Quantity filled = 0;
            for (const Trade& t : *trades) { print_trade(t); filled += t.quantity; }
            buf.assign(trades->begin(), trades->end());
            if (filled < cmd->quantity) {
                std::cout << "  rests  " << (cmd->quantity - filled) << " @ " << cmd->price
                          << "  (order #" << cmd->id << ", back of the queue)\n";
            }
            break;
        }
    }
    ++applied;
    trades_total += buf.size();
    return true;
}

} // namespace

int main(int argc, char** argv) {
    OrderBook book(kMinPrice, kMaxPrice);
    std::vector<Trade> buf;
    std::size_t applied = 0, trades_total = 0;

    if (argc > 1) {                                        // replay mode
        std::ifstream in(argv[1]);
        if (!in) {
            std::cerr << "error: cannot open '" << argv[1] << "'\n";
            return 1;
        }
        std::cout << "replaying " << argv[1] << "\n\n";
        std::string line;
        while (std::getline(in, line)) {
            if (!handle_line(line, book, buf, applied, trades_total)) break;
        }
        std::cout << "\napplied " << applied << " commands, " << trades_total
                  << " trades\n\nfinal ";
        print_book(book);
        return 0;
    }

    // Interactive mode.
    const bool tty = ME_STDIN_IS_TTY;
    std::cout << "match_cli — price-time-priority matching engine (HELP for commands)\n";
    std::string line;
    while (true) {
        if (tty) std::cout << "> " << std::flush;
        if (!std::getline(std::cin, line)) break;
        if (!handle_line(line, book, buf, applied, trades_total)) break;
    }
    std::cout << "session: " << applied << " commands, " << trades_total << " trades\n";
    return 0;
}
