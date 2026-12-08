#include "apex/core/order.hpp"
#include "apex/orderbook/order_book.hpp"

#include <cstdlib>
#include <iostream>

namespace {

void submit_and_report(apex::OrderBook& book, const apex::Order& order) {
    apex::print_order(std::cout, order);
    const apex::SubmitResult result = book.submit(order);
    std::cout << "  -> " << apex::to_string(result.status) << '\n';

    for (const apex::Trade& trade : result.trades) {
        std::cout << "     ";
        apex::print_trade(std::cout, trade);
        std::cout << '\n';
    }
    if (result.status == apex::SubmitStatus::Accepted) {
        std::cout << "     filled " << result.filled << ", resting " << result.resting
                  << ", cancelled " << result.cancelled << '\n';
    }

    if (!book.check_invariants()) {
        std::cerr << "INVARIANT VIOLATION after order #" << order.id << '\n';
        std::exit(1);
    }
}

}  // namespace

int main() {
    using apex::Order;
    using apex::OrderType;
    using apex::Side;

    constexpr auto Limit = OrderType::Limit;
    constexpr auto Market = OrderType::Market;

    apex::OrderBook book;

    std::cout << "=== Build the starting book ===\n";
    submit_and_report(book, {1, Side::Sell, Limit, 1000500, 80});   // $100.05
    submit_and_report(book, {2, Side::Sell, Limit, 1000500, 20});   // $100.05, behind #1
    submit_and_report(book, {3, Side::Sell, Limit, 1001000, 300});  // $100.10
    submit_and_report(book, {4, Side::Buy, Limit, 1000000, 100});   // $100.00
    submit_and_report(book, {5, Side::Buy, Limit, 999900, 200});    // $99.99
    book.print(std::cout);

    std::cout << "\n=== Time priority: #1 arrived before #2, so #1 fills first ===\n";
    submit_and_report(book, {6, Side::Buy, Limit, 1000500, 50});

    std::cout << "\n=== Sweep two price levels; trades happen at the RESTING prices ===\n";
    submit_and_report(book, {7, Side::Buy, Limit, 1001000, 100});

    std::cout << "\n=== Market sell walks down the bids ===\n";
    submit_and_report(book, {8, Side::Sell, Market, 0, 250});

    std::cout << "\n=== Partial fill, remainder rests in the book ===\n";
    submit_and_report(book, {9, Side::Buy, Limit, 1002000, 400});
    book.print(std::cout);

    std::cout << "\n=== Market buy with no asks: nothing to trade, all cancelled ===\n";
    submit_and_report(book, {10, Side::Buy, Market, 0, 10});

    std::cout << "\n=== Rejections ===\n";
    submit_and_report(book, {11, Side::Buy, Market, 1000000, 10});  // market order with a price
    submit_and_report(book, {9, Side::Sell, Limit, 1005000, 10});   // #9 is still active

    std::cout << "\n=== Final book (" << book.order_count() << " resting orders) ===\n";
    book.print(std::cout);
    std::cout << "\nAll invariants held after every order.\n";
}
