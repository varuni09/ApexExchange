#pragma once

#include "apex/core/order.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <iosfwd>
#include <list>
#include <map>
#include <optional>
#include <string_view>
#include <unordered_map>

namespace apex {

enum class AddResult : std::uint8_t { Accepted, Invalid, DuplicateId };

std::string_view to_string(AddResult result);

// Phase 1 order book: stores resting orders only. There is NO matching yet,
// so the book can become "crossed" (best bid >= best ask). Matching is Phase 2.
class OrderBook {
public:
    AddResult add(const Order& order);
    bool cancel(std::uint64_t order_id);

    std::optional<std::int64_t> best_bid() const;
    std::optional<std::int64_t> best_ask() const;
    std::optional<std::int64_t> spread() const;

    std::size_t order_count() const { return index_.size(); }

    // Shows up to max_levels price levels on each side.
    void print(std::ostream& out, std::size_t max_levels = 5) const;

private:
    // All orders at one price, oldest at the front (FIFO = time priority).
    using Level = std::list<Order>;

    std::map<std::int64_t, Level, std::greater<>> bids_;  // highest price first
    std::map<std::int64_t, Level> asks_;                  // lowest price first

    // Where an order lives, so cancel() can find it without searching.
    struct Location {
        Side side;
        std::int64_t price;
        Level::iterator position;
    };
    std::unordered_map<std::uint64_t, Location> index_;
};

}  // namespace apex