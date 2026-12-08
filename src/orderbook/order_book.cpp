#include "apex/orderbook/order_book.hpp"

#include <iterator>
#include <ostream>
#include <vector>

namespace apex {

std::string_view to_string(AddResult result) {
    switch (result) {
        case AddResult::Accepted:    return "ACCEPTED";
        case AddResult::Invalid:     return "REJECTED (invalid)";
        case AddResult::DuplicateId: return "REJECTED (duplicate id)";
    }
    return "UNKNOWN";
}

AddResult OrderBook::add(const Order& order) {
    if (!is_valid(order)) {
        return AddResult::Invalid;
    }
    if (index_.find(order.id) != index_.end()) {
        return AddResult::DuplicateId;
    }

    // operator[] creates an empty level if this price doesn't exist yet.
    Level& level = (order.side == Side::Buy) ? bids_[order.price] : asks_[order.price];
    level.push_back(order);  // newest order goes to the back of the queue

    index_.emplace(order.id, Location{order.side, order.price, std::prev(level.end())});
    return AddResult::Accepted;
}

bool OrderBook::cancel(std::uint64_t order_id) {
    const auto found = index_.find(order_id);
    if (found == index_.end()) {
        return false;
    }
    const Location& location = found->second;

    // Works for both bids_ and asks_ even though their types differ.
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

std::optional<std::int64_t> OrderBook::best_bid() const {
    if (bids_.empty()) {
        return std::nullopt;
    }
    return bids_.begin()->first;
}

std::optional<std::int64_t> OrderBook::best_ask() const {
    if (asks_.empty()) {
        return std::nullopt;
    }
    return asks_.begin()->first;
}

std::optional<std::int64_t> OrderBook::spread() const {
    const auto bid = best_bid();
    const auto ask = best_ask();
    if (!bid || !ask) {
        return std::nullopt;
    }
    return *ask - *bid;
}

namespace {

std::uint64_t total_quantity(const std::list<Order>& level) {
    std::uint64_t total = 0;
    for (const Order& order : level) {
        total += order.quantity;
    }
    return total;
}

void print_level(std::ostream& out, std::string_view label, std::int64_t price,
                 const std::list<Order>& level) {
    out << "  " << label << "  ";
    print_price(out, price);
    out << "  x " << total_quantity(level) << "  (" << level.size() << " orders)\n";
}

}  // namespace

void OrderBook::print(std::ostream& out, std::size_t max_levels) const {
    // Asks are printed highest-first so the best ask sits just above the spread.
    std::vector<decltype(asks_)::const_iterator> shown_asks;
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

}  // namespace apex