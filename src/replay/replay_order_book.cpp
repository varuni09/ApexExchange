#include "apex/replay/replay_order_book.hpp"

#include <algorithm>
#include <iterator>

namespace apex {

bool ReplayOrderBook::add(std::uint64_t id, Side side,
                          std::uint32_t quantity, std::int64_t price) {
    if (id == 0 || quantity == 0 || price <= 0 || index_.contains(id)) {
        return false;
    }

    Level& level = (side == Side::Buy) ? bids_[price] : asks_[price];

    level.push_back(RestingOrder{id, side, price, quantity});

    index_.emplace(
        id, Location{side, price, std::prev(level.end())});

    return true;
}

void ReplayOrderBook::remove_order(
    std::unordered_map<std::uint64_t, Location>::iterator found) {

    const Location location = found->second;

    auto remove_from = [&location](auto& levels) {
        auto level = levels.find(location.price);

        level->second.erase(location.position);

        if (level->second.empty()) {
            levels.erase(level);
        }
    };

    if (location.side == Side::Buy) {
        remove_from(bids_);
    } else {
        remove_from(asks_);
    }

    index_.erase(found);
}

bool ReplayOrderBook::execute(std::uint64_t id,
                              std::uint32_t quantity) {
    auto found = index_.find(id);

    if (found == index_.end() || quantity == 0 ||
        quantity > found->second.position->quantity) {
        return false;
    }

    found->second.position->quantity -= quantity;

    if (found->second.position->quantity == 0) {
        remove_order(found);
    }

    return true;
}

bool ReplayOrderBook::cancel(std::uint64_t id,
                             std::uint32_t quantity) {
    return execute(id, quantity);
}

bool ReplayOrderBook::erase(std::uint64_t id) {
    auto found = index_.find(id);

    if (found == index_.end()) {
        return false;
    }

    remove_order(found);
    return true;
}

bool ReplayOrderBook::replace(std::uint64_t old_id,
                              std::uint64_t new_id,
                              std::uint32_t quantity,
                              std::int64_t price) {
    auto found = index_.find(old_id);

    if (found == index_.end() || new_id == 0 ||
        new_id == old_id || index_.contains(new_id) ||
        quantity == 0 || price <= 0) {
        return false;
    }

    const Side side = found->second.side;

    remove_order(found);

    return add(new_id, side, quantity, price);
}

std::optional<std::int64_t> ReplayOrderBook::best_bid() const {
    if (bids_.empty()) {
        return std::nullopt;
    }

    return bids_.begin()->first;
}

std::optional<std::int64_t> ReplayOrderBook::best_ask() const {
    if (asks_.empty()) {
        return std::nullopt;
    }

    return asks_.begin()->first;
}

std::size_t ReplayOrderBook::order_count() const {
    return index_.size();
}

std::uint64_t ReplayOrderBook::total_quantity() const {
    std::uint64_t total = 0;

    for (const auto& entry : bids_) {
        for (const auto& order : entry.second) {
            total += order.quantity;
        }
    }

    for (const auto& entry : asks_) {
        for (const auto& order : entry.second) {
            total += order.quantity;
        }
    }

    return total;
}

std::vector<RestingOrder> ReplayOrderBook::snapshot() const {
    std::vector<RestingOrder> result;
    result.reserve(index_.size());

    for (const auto& entry : bids_) {
        result.insert(result.end(),
                      entry.second.begin(), entry.second.end());
    }

    for (const auto& entry : asks_) {
        result.insert(result.end(),
                      entry.second.begin(), entry.second.end());
    }

    return result;
}

bool ReplayOrderBook::check_invariants() const {
    std::size_t stored_orders = 0;

    auto check_side = [&](const auto& levels, Side expected_side) {
        for (const auto& entry : levels) {
            const auto price = entry.first;
            const auto& level = entry.second;

            if (level.empty()) {
                return false;
            }

            for (auto it = level.begin(); it != level.end(); ++it) {
                ++stored_orders;

                if (it->id == 0 || it->quantity == 0 ||
                    it->price != price || it->side != expected_side) {
                    return false;
                }

                const auto found = index_.find(it->id);

                if (found == index_.end() ||
                    found->second.position != it ||
                    found->second.price != price ||
                    found->second.side != expected_side) {
                    return false;
                }
            }
        }

        return true;
    };

    if (!check_side(bids_, Side::Buy) ||
        !check_side(asks_, Side::Sell)) {
        return false;
    }

    return stored_orders == index_.size();
}

}  // namespace apex

namespace apex {

std::vector<PriceLevel> ReplayOrderBook::bid_depth(
    std::size_t levels) const {

    std::vector<PriceLevel> result;
    result.reserve(std::min(levels, bids_.size()));

    for (const auto& [price, orders] : bids_) {
        if (result.size() >= levels) {
            break;
        }

        std::uint64_t quantity = 0;

        for (const auto& order : orders) {
            quantity += order.quantity;
        }

        result.push_back({price, quantity});
    }

    return result;
}

std::vector<PriceLevel> ReplayOrderBook::ask_depth(
    std::size_t levels) const {

    std::vector<PriceLevel> result;
    result.reserve(std::min(levels, asks_.size()));

    for (const auto& [price, orders] : asks_) {
        if (result.size() >= levels) {
            break;
        }

        std::uint64_t quantity = 0;

        for (const auto& order : orders) {
            quantity += order.quantity;
        }

        result.push_back({price, quantity});
    }

    return result;
}

}  // namespace apex
