#pragma once

#include "apex/core/order.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <map>
#include <optional>
#include <unordered_map>
#include <vector>

namespace apex {

struct PriceLevel {
    std::int64_t price;
    std::uint64_t quantity;

    bool operator==(const PriceLevel&) const = default;
};

struct RestingOrder {
    std::uint64_t id;
    Side side;
    std::int64_t price;
    std::uint32_t quantity;

    bool operator==(const RestingOrder&) const = default;
};

class ReplayOrderBook {
public:
    bool add(std::uint64_t id, Side side, std::uint32_t quantity,
             std::int64_t price);

    bool execute(std::uint64_t id, std::uint32_t quantity);
    bool cancel(std::uint64_t id, std::uint32_t quantity);
    bool erase(std::uint64_t id);

    bool replace(std::uint64_t old_id, std::uint64_t new_id,
                 std::uint32_t quantity, std::int64_t price);

    std::optional<std::int64_t> best_bid() const;
    std::optional<std::int64_t> best_ask() const;

    std::size_t order_count() const;
    std::uint64_t total_quantity() const;

    std::vector<RestingOrder> snapshot() const;

    std::vector<PriceLevel> bid_depth(std::size_t levels = 5) const;
    std::vector<PriceLevel> ask_depth(std::size_t levels = 5) const;

    bool check_invariants() const;

private:
    using Level = std::list<RestingOrder>;

    std::map<std::int64_t, Level, std::greater<>> bids_;
    std::map<std::int64_t, Level> asks_;

    struct Location {
        Side side;
        std::int64_t price;
        Level::iterator position;
    };

    std::unordered_map<std::uint64_t, Location> index_;

    void remove_order(
        std::unordered_map<std::uint64_t, Location>::iterator found);
};

}  // namespace apex
