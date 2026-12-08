#pragma once

#include <cstdint>
#include <iosfwd>
#include <string_view>

namespace apex {

enum class Side : std::uint8_t { Buy, Sell };

struct Order {
    std::uint64_t id;
    Side side;
    std::int64_t price;      // in ticks: 1 tick = $0.0001
    std::uint32_t quantity;  // number of shares
};

inline constexpr std::int64_t kTicksPerDollar = 10'000;

std::string_view to_string(Side side);

// Valid = real id (0 is reserved), positive price, positive quantity.
bool is_valid(const Order& order);

// Writes e.g. "#1 BUY 100 @ $100.3000" using only integer arithmetic.
void print_order(std::ostream& out, const Order& order);

}  // namespace apex