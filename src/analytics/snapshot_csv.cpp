#include "apex/analytics/snapshot_csv.hpp"

#include <ostream>
#include <string>

namespace apex {
namespace {

void write_optional(std::ostream& out,
                    const std::optional<std::int64_t>& value) {
    if (value) {
        out << *value;
    }
}

void write_symbol(std::ostream& out, std::string_view symbol) {
    const bool quote = symbol.find_first_of(",\"\r\n") !=
                       std::string_view::npos;

    if (!quote) {
        out << symbol;
        return;
    }

    out << '"';
    for (char ch : symbol) {
        if (ch == '"') {
            out << '"';
        }
        out << ch;
    }
    out << '"';
}

}  // namespace

void write_snapshot_csv_header(std::ostream& out, std::size_t depth) {
    out << "timestamp_ns,symbol,best_bid_price_1e4,"
           "best_ask_price_1e4,spread_price_1e4,midpoint_price_1e4,"
           "bid_quantity,ask_quantity";

    for (std::size_t i = 1; i <= depth; ++i) {
        out << ",bid_" << i << "_price_1e4,bid_" << i << "_quantity"
            << ",ask_" << i << "_price_1e4,ask_" << i << "_quantity";
    }

    out << '\n';
}

void write_snapshot_csv_row(std::ostream& out,
                            std::uint64_t timestamp_ns,
                            std::string_view symbol,
                            const MarketSnapshot& snapshot,
                            std::size_t depth) {
    out << timestamp_ns << ',';
    write_symbol(out, symbol);
    out << ',';

    write_optional(out, snapshot.best_bid);
    out << ',';
    write_optional(out, snapshot.best_ask);
    out << ',';
    write_optional(out, snapshot.spread);
    out << ',';
    write_optional(out, snapshot.midpoint);

    out << ',' << snapshot.bid_quantity
        << ',' << snapshot.ask_quantity;

    for (std::size_t i = 0; i < depth; ++i) {
        out << ',';

        if (i < snapshot.bids.size()) {
            out << snapshot.bids[i].price << ','
                << snapshot.bids[i].quantity;
        } else {
            out << ',';
        }

        out << ',';

        if (i < snapshot.asks.size()) {
            out << snapshot.asks[i].price << ','
                << snapshot.asks[i].quantity;
        } else {
            out << ',';
        }
    }

    out << '\n';
}

}  // namespace apex
