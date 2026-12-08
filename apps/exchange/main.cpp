#include "apex/core/order.hpp"
#include "apex/orderbook/order_book.hpp"

#include <iostream>
#include <vector>

int main() {
    using apex::Order;
    using apex::Side;

    apex::OrderBook book;

    // None of these cross (all bids < all asks), because there is no matching yet.
    const std::vector<Order> orders = {
        {1, Side::Buy, 1000000, 100},   // $100.0000
        {2, Side::Buy, 1000000, 50},    // same price, arrives later -> behind #1
        {3, Side::Buy, 999900, 200},    // $99.9900
        {4, Side::Sell, 1000500, 80},   // $100.0500
        {5, Side::Sell, 1001000, 300},  // $100.1000
        {6, Side::Sell, 1000500, 20},   // same price as #4, behind it
        {2, Side::Buy, 999800, 10},     // duplicate id -> rejected
        {7, Side::Sell, 1000500, 0},    // zero quantity -> rejected
    };

    for (const Order& order : orders) {
        apex::print_order(std::cout, order);
        std::cout << "  -> " << apex::to_string(book.add(order)) << '\n';
    }

    std::cout << "\nBook with " << book.order_count() << " resting orders:\n";
    book.print(std::cout);

    std::cout << "\nCancel #4: " << (book.cancel(4) ? "OK" : "NOT FOUND") << '\n';
    std::cout << "Cancel #4 again: " << (book.cancel(4) ? "OK" : "NOT FOUND") << '\n';
    std::cout << "Cancel #1: " << (book.cancel(1) ? "OK" : "NOT FOUND") << '\n';

    std::cout << "\nBook with " << book.order_count() << " resting orders:\n";
    book.print(std::cout);
}