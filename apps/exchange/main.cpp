#include <cstdint>
#include <iomanip>
#include <iostream>
#include <string_view>
#include <vector>

enum class Side : std::uint8_t { Buy, Sell };

struct Order {
    std::uint64_t id;
    Side side;
    std::int64_t price;      // in ticks: 1 tick = $0.0001
    std::uint32_t quantity;  // number of shares
};

constexpr std::int64_t kTicksPerDollar = 10'000;

std::string_view to_string(Side side) {
    switch (side) {
        case Side::Buy:  return "BUY";
        case Side::Sell: return "SELL";
    }
    return "UNKNOWN";  // unreachable for valid enum values, required by the compiler
}

// Valid = real id (0 is reserved), positive price, positive quantity.
bool is_valid(const Order& order) {
    return order.id != 0 && order.price > 0 && order.quantity > 0;
}

// Prints e.g. "#1 BUY 100 @ $100.3000" using only integer arithmetic.
void print_order(const Order& order) {
    const bool negative = order.price < 0;
    const std::int64_t magnitude = negative ? -order.price : order.price;

    std::cout << '#' << order.id << ' ' << to_string(order.side) << ' '
              << order.quantity << " @ " << (negative ? "-$" : "$")
              << magnitude / kTicksPerDollar << '.'
              << std::setw(4) << std::setfill('0') << magnitude % kTicksPerDollar
              << std::setfill(' ');
}

int main() {
    const std::vector<Order> orders = {
        {1, Side::Buy, 1003000, 100},
        {2, Side::Sell, 5, 10},
        {3, Side::Buy, 1000000, 0},
        {4, Side::Sell, -500, 10},
        {0, Side::Buy, 1000000, 10},
        {6, Side::Sell, 1004500, 250},
    };

    std::uint64_t total_buy = 0;
    std::uint64_t total_sell = 0;

    for (const Order& order : orders) {
        print_order(order);
        const bool valid = is_valid(order);
        std::cout << (valid ? "  VALID\n" : "  INVALID\n");

        if (!valid) {
            continue;
        }
        if (order.side == Side::Buy) {
            total_buy += order.quantity;
        } else {
            total_sell += order.quantity;
        }
    }

    std::cout << "Total valid BUY quantity:  " << total_buy << '\n';
    std::cout << "Total valid SELL quantity: " << total_sell << '\n';
}