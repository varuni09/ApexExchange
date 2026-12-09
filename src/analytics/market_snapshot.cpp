#include "apex/analytics/market_snapshot.hpp"

namespace apex {

MarketSnapshot capture_snapshot(
    const ReplayOrderBook& book,
    std::size_t depth) {

    MarketSnapshot result;

    result.best_bid = book.best_bid();
    result.best_ask = book.best_ask();

    result.bids = book.bid_depth(depth);
    result.asks = book.ask_depth(depth);

    for (const auto& level : result.bids) {
        result.bid_quantity += level.quantity;
    }

    for (const auto& level : result.asks) {
        result.ask_quantity += level.quantity;
    }

    if (result.best_bid && result.best_ask) {
        result.spread = *result.best_ask - *result.best_bid;
        result.midpoint =
            *result.best_bid + (*result.spread / 2);
    }

    return result;
}

}  // namespace apex
