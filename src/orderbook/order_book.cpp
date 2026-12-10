#include "apex/orderbook/order_book.hpp"

#include <algorithm>
#include <iterator>
#include <ostream>

namespace apex {

std::string_view to_string(SubmitStatus status) {
    switch (status) {
        case SubmitStatus::Accepted:            return "ACCEPTED";
        case SubmitStatus::RejectedInvalid:     return "REJECTED (invalid)";
        case SubmitStatus::RejectedDuplicateId: return "REJECTED (duplicate id)";
    }
    return "UNKNOWN";
}

void print_trade(std::ostream& out, const Trade& trade) {
    out << "TRADE " << trade.quantity << " @ ";
    print_price(out, trade.price);
    out << "  (buy #" << trade.buy_order_id << ", sell #" << trade.sell_order_id
        << ", aggressor " << to_string(trade.aggressor) << ')';
}

namespace {

// Matches `incoming` against one side of the book (the opposite side).
// `crosses(level_price)` says whether incoming is willing to trade at that price.
// Works for both bids_ and asks_ because it is a template.
template <typename SideMap, typename Index, typename Crosses>
void match_against(SideMap& book_side, Index& index, Order& incoming,
                   Crosses crosses, std::vector<Trade>& trades) {
    while (incoming.quantity > 0 && !book_side.empty()) {
        auto level_it = book_side.begin();  // best price on the opposite side
        if (!crosses(level_it->first)) {
            break;  // best opposite price is too expensive: stop matching
        }

        auto& level = level_it->second;
        while (incoming.quantity > 0 && !level.empty()) {
            Order& resting = level.front();  // oldest order at this price
            const std::uint32_t qty = std::min(incoming.quantity, resting.quantity);

            const bool incoming_is_buy = incoming.side == Side::Buy;
            trades.push_back(Trade{
                incoming_is_buy ? incoming.id : resting.id,
                incoming_is_buy ? resting.id : incoming.id,
                resting.price,
                qty,
                incoming.side,
            });

            incoming.quantity -= qty;
            resting.quantity -= qty;

            if (resting.quantity == 0) {
                index.erase(resting.id);  // erase from index BEFORE pop_front destroys `resting`
                level.pop_front();
            }
        }

        if (level.empty()) {
            book_side.erase(level_it);
        }
    }
}

}  // namespace

template <class Nodes>
BasicOrderBook<Nodes>::BasicOrderBook(std::size_t expected_orders)
    : bids_(std::greater<>{},
            Nodes::template allocator<std::pair<const std::int64_t, Level>>(resource_)),
      asks_(std::less<std::int64_t>{},
            Nodes::template allocator<std::pair<const std::int64_t, Level>>(resource_)),
      index_(0, std::hash<std::uint64_t>{}, std::equal_to<std::uint64_t>{},
             Nodes::template allocator<std::pair<const std::uint64_t, Location>>(resource_)) {
    index_.reserve(expected_orders);  // reserve(0) is a no-op
}

template <class Nodes>
SubmitSummary BasicOrderBook<Nodes>::submit(const Order& order, std::vector<Trade>& trades) {
    SubmitSummary result;

    if (!is_valid(order)) {
        result.status = SubmitStatus::RejectedInvalid;
        return result;
    }
    if (index_.contains(order.id)) {
        result.status = SubmitStatus::RejectedDuplicateId;
        return result;
    }

    Order incoming = order;  // working copy; its quantity shrinks as it fills
    const bool is_market = incoming.type == OrderType::Market;

    if (incoming.side == Side::Buy) {
        match_against(asks_, index_, incoming,
                      [&](std::int64_t ask) { return is_market || ask <= incoming.price; },
                      trades);
    } else {
        match_against(bids_, index_, incoming,
                      [&](std::int64_t bid) { return is_market || bid >= incoming.price; },
                      trades);
    }

    result.filled = order.quantity - incoming.quantity;

    if (incoming.quantity > 0) {
        if (is_market) {
            result.cancelled = incoming.quantity;  // market orders never rest
        } else {
            rest(incoming);
            result.resting = incoming.quantity;
        }
    }
    return result;
}

template <class Nodes>
SubmitResult BasicOrderBook<Nodes>::submit(const Order& order) {
    SubmitResult result;
    const SubmitSummary summary = submit(order, result.trades);
    result.status = summary.status;
    result.filled = summary.filled;
    result.resting = summary.resting;
    result.cancelled = summary.cancelled;
    return result;
}

template <class Nodes>
void BasicOrderBook<Nodes>::rest(const Order& order) {
    Level& level = (order.side == Side::Buy) ? bids_[order.price] : asks_[order.price];
    level.push_back(order);  // newest order goes to the back of the queue
    index_.emplace(order.id, Location{order.side, order.price, std::prev(level.end())});
}

template <class Nodes>
bool BasicOrderBook<Nodes>::cancel(std::uint64_t order_id) {
    const auto found = index_.find(order_id);
    if (found == index_.end()) {
        return false;
    }
    const Location& location = found->second;

    auto remove_from = [&location](auto& side_map) {
        const auto level = side_map.find(location.price);
        level->second.erase(location.position);
        if (level->second.empty()) {
            side_map.erase(level);  // never leave empty price levels behind
        }
    };

    if (location.side == Side::Buy) {
        remove_from(bids_);
    } else {
        remove_from(asks_);
    }
    index_.erase(found);
    return true;
}

template <class Nodes>
std::optional<std::int64_t> BasicOrderBook<Nodes>::best_bid() const {
    if (bids_.empty()) {
        return std::nullopt;
    }
    return bids_.begin()->first;
}

template <class Nodes>
std::optional<std::int64_t> BasicOrderBook<Nodes>::best_ask() const {
    if (asks_.empty()) {
        return std::nullopt;
    }
    return asks_.begin()->first;
}

template <class Nodes>
std::optional<std::int64_t> BasicOrderBook<Nodes>::spread() const {
    const auto bid = best_bid();
    const auto ask = best_ask();
    if (!bid || !ask) {
        return std::nullopt;
    }
    return *ask - *bid;
}

template <class Nodes>
std::vector<Order> BasicOrderBook<Nodes>::snapshot() const {
    std::vector<Order> orders;
    orders.reserve(index_.size());
    for (const auto& [price, level] : bids_) {
        orders.insert(orders.end(), level.begin(), level.end());
    }
    for (const auto& [price, level] : asks_) {
        orders.insert(orders.end(), level.begin(), level.end());
    }
    return orders;
}

template <class Nodes>
bool BasicOrderBook<Nodes>::check_invariants() const {
    // 1. Never crossed after matching.
    const auto bid = best_bid();
    const auto ask = best_ask();
    if (bid && ask && *bid >= *ask) {
        return false;
    }

    // 2-4. Every level non-empty, every order positive, on the right side and price,
    //      and present in the index at exactly this position.
    std::size_t stored_orders = 0;
    auto check_side = [&](const auto& side_map, Side expected_side) {
        for (const auto& [price, level] : side_map) {
            if (level.empty()) {
                return false;
            }
            for (auto it = level.begin(); it != level.end(); ++it) {
                ++stored_orders;
                if (it->quantity == 0 || it->price != price || it->side != expected_side) {
                    return false;
                }
                const auto found = index_.find(it->id);
                if (found == index_.end() || found->second.position != it ||
                    found->second.price != price || found->second.side != expected_side) {
                    return false;
                }
            }
        }
        return true;
    };

    if (!check_side(bids_, Side::Buy) || !check_side(asks_, Side::Sell)) {
        return false;
    }

    // 5. Index has no extra (stale) entries.
    return stored_orders == index_.size();
}

namespace {

template <class LevelT>
std::uint64_t total_quantity(const LevelT& level) {
    std::uint64_t total = 0;
    for (const Order& order : level) {
        total += order.quantity;
    }
    return total;
}

template <class LevelT>
void print_level(std::ostream& out, std::string_view label, std::int64_t price,
                 const LevelT& level) {
    out << "  " << label << "  ";
    print_price(out, price);
    out << "  x " << total_quantity(level) << "  (" << level.size() << " orders)\n";
}

}  // namespace

template <class Nodes>
void BasicOrderBook<Nodes>::print(std::ostream& out, std::size_t max_levels) const {
    std::vector<typename decltype(asks_)::const_iterator> shown_asks;
    for (auto it = asks_.begin(); it != asks_.end() && shown_asks.size() < max_levels; ++it) {
        shown_asks.push_back(it);
    }
    for (auto it = shown_asks.rbegin(); it != shown_asks.rend(); ++it) {
        print_level(out, "ASK", (*it)->first, (*it)->second);
    }

    out << "  ----- spread: ";
    if (const auto s = spread()) {
        print_price(out, *s);
    } else {
        out << "n/a";
    }
    out << " -----\n";

    std::size_t shown_bids = 0;
    for (auto it = bids_.begin(); it != bids_.end() && shown_bids < max_levels; ++it, ++shown_bids) {
        print_level(out, "BID", it->first, it->second);
    }
}

// The two supported allocation policies. Everything above is shared by both.
template class BasicOrderBook<StdNodes>;
template class BasicOrderBook<PooledNodes>;
template class BasicOrderBook<FreeListNodes>;
template class BasicOrderBook<FreeListTouchedNodes>;

}  // namespace apex
