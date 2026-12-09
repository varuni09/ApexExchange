#pragma once

#include "apex/marketdata/itch.hpp"
#include "apex/replay/replay_order_book.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>

namespace apex {

struct ReplayStats {
    std::uint64_t messages = 0;
    std::uint64_t adds = 0;
    std::uint64_t executions = 0;
    std::uint64_t cancellations = 0;
    std::uint64_t deletions = 0;
    std::uint64_t replacements = 0;
    std::uint64_t directory_entries = 0;
    std::uint64_t ignored = 0;
    std::uint64_t rejected = 0;
};

class ReplayEngine {
public:
    void process(const itch::Message& message);

    const ReplayOrderBook* find_book(std::uint16_t stock_locate) const;

    const ReplayStats& stats() const {
        return stats_;
    }

    std::size_t stock_count() const {
        return books_.size();
    }

    const std::unordered_map<std::uint16_t, itch::Symbol>& directory() const {
        return directory_;
    }

private:
    std::unordered_map<std::uint16_t, ReplayOrderBook> books_;

    std::unordered_map<std::uint16_t, itch::Symbol> directory_;

    ReplayStats stats_;
};

}  // namespace apex
