#pragma once

#include "apex/analytics/market_snapshot.hpp"

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <string_view>

namespace apex {

void write_snapshot_csv_header(std::ostream& out,
                               std::size_t depth = 5);

void write_snapshot_csv_row(std::ostream& out,
                            std::uint64_t timestamp_ns,
                            std::string_view symbol,
                            const MarketSnapshot& snapshot,
                            std::size_t depth = 5);

}  // namespace apex
