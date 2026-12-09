#pragma once

#include <cstdint>
#include <iosfwd>
#include <string_view>

namespace apex {

enum class Side : std::uint8_t { Buy, Sell };
enum class OrderType : std::uint8_t { Limit, Market };

struct Order {
    std::uint64_t id;
    Side side;
    OrderType type;
    std::int64_t price;      // in ticks: 1 tick = $0.0001. Must be 0 for market orders.
    std::uint32_t quantity;  // number of shares

    bool operator==(const Order& other) const {
        return id == other.id && side == other.side && type == other.type &&
               price == other.price && quantity == other.quantity;
    }
};

inline constexpr std::int64_t kTicksPerDollar = 10'000;

std::string_view to_string(Side side);
std::string_view to_string(OrderType type);

// Valid = real id (0 is reserved), positive quantity, and
//   limit order:  price > 0
//   market order: price == 0 (a market order has no price; a non-zero one is a client mistake)
bool is_valid(const Order& order);

// Writes a tick price as dollars, e.g. 1003000 -> "$100.3000". Integer math only.
void print_price(std::ostream& out, std::int64_t price);

// Writes e.g. "#1 BUY LIMIT 100 @ $100.3000" or "#2 SELL MARKET 50".
void print_order(std::ostream& out, const Order& order);

}  // namespace apex
