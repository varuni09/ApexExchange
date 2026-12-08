#include "apex/core/order.hpp"

#include <cstdint>
#include <iostream>
#include <vector>

int main() {
    using apex::Order;
    using apex::Side;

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
        apex::print_order(std::cout, order);
        const bool valid = apex::is_valid(order);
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