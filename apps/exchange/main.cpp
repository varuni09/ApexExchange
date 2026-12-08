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

std::string_view to_string(Side side) {
    (void)side;
    return "TODO";
}

bool is_valid(const Order& order) {
    (void)order;
    return true;
}

void print_order(const Order& order) {
    (void)order;
}

int main() {
    std::vector<Order> orders = {
        {1, Side::Buy, 1003000, 100},
        {2, Side::Sell, 5, 10},
        {3, Side::Buy, 1000000, 0},
        {4, Side::Sell, -500, 10},
        {0, Side::Buy, 1000000, 10},
        {6, Side::Sell, 1004500, 250},
    };

    std::cout << "Loaded " << orders.size() << " orders\n";
}