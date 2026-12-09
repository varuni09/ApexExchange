#pragma once

#include "apex/replay/replay_order_book.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace apex {

struct MarketSnapshot {
    std::optional<std::int64_t> best_bid;
    std::optional<std::int64_t> best_ask;

    std::uint64_t bid_quantity = 0;
    std::uint64_t ask_quantity = 0;

    std::optional<std::int64_t> midpoint;
    std::optional<std::int64_t> spread;

    std::vector<PriceLevel> bids;
    std::vector<PriceLevel> asks;
};

MarketSnapshot capture_snapshot(
    const ReplayOrderBook& book,
    std::size_t depth = 5);

}  // namespace apex
