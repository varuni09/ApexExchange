#include "apex/core/order.hpp"

#include <iomanip>
#include <ostream>

namespace apex {

std::string_view to_string(Side side) {
    switch (side) {
        case Side::Buy:  return "BUY";
        case Side::Sell: return "SELL";
    }
    return "UNKNOWN";  // unreachable for valid enum values, required by the compiler
}

bool is_valid(const Order& order) {
    return order.id != 0 && order.price > 0 && order.quantity > 0;
}

void print_price(std::ostream& out, std::int64_t price) {
    const bool negative = price < 0;
    const std::int64_t magnitude = negative ? -price : price;

    out << (negative ? "-$" : "$") << magnitude / kTicksPerDollar << '.'
        << std::setw(4) << std::setfill('0') << magnitude % kTicksPerDollar
        << std::setfill(' ');
}

void print_order(std::ostream& out, const Order& order) {
    out << '#' << order.id << ' ' << to_string(order.side) << ' '
        << order.quantity << " @ ";
    print_price(out, order.price);
}

}  // namespace apex