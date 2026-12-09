#include "apex/replay/replay_engine.hpp"

#include <type_traits>
#include <variant>

namespace apex {

void ReplayEngine::process(const itch::Message& message) {
    ++stats_.messages;

    std::visit([this](const auto& event) {
        using T = std::decay_t<decltype(event)>;

        if constexpr (std::is_same_v<T, itch::StockDirectory>) {
            directory_[event.header.stock_locate] = event.stock;
            ++stats_.directory_entries;

        } else if constexpr (std::is_same_v<T, itch::AddOrder>) {
            const bool success =
                books_[event.header.stock_locate].add(
                    event.order_ref,
                    event.side,
                    event.shares,
                    event.price);

            success ? ++stats_.adds : ++stats_.rejected;

        } else if constexpr (std::is_same_v<T, itch::OrderExecuted>) {
            const auto found = books_.find(event.header.stock_locate);

            if (found != books_.end() &&
                found->second.execute(event.order_ref,
                                      event.executed_shares)) {
                ++stats_.executions;
            } else {
                ++stats_.rejected;
            }

        } else if constexpr (
            std::is_same_v<T, itch::OrderExecutedWithPrice>) {
            const auto found = books_.find(event.header.stock_locate);

            if (found != books_.end() &&
                found->second.execute(event.order_ref,
                                      event.executed_shares)) {
                ++stats_.executions;
            } else {
                ++stats_.rejected;
            }

        } else if constexpr (std::is_same_v<T, itch::OrderCancel>) {
            const auto found = books_.find(event.header.stock_locate);

            if (found != books_.end() &&
                found->second.cancel(event.order_ref,
                                     event.cancelled_shares)) {
                ++stats_.cancellations;
            } else {
                ++stats_.rejected;
            }

        } else if constexpr (std::is_same_v<T, itch::OrderDelete>) {
            const auto found = books_.find(event.header.stock_locate);

            if (found != books_.end() &&
                found->second.erase(event.order_ref)) {
                ++stats_.deletions;
            } else {
                ++stats_.rejected;
            }

        } else if constexpr (std::is_same_v<T, itch::OrderReplace>) {
            const auto found = books_.find(event.header.stock_locate);

            if (found != books_.end() &&
                found->second.replace(
                    event.original_order_ref,
                    event.new_order_ref,
                    event.shares,
                    event.price)) {
                ++stats_.replacements;
            } else {
                ++stats_.rejected;
            }

        } else {
            // P, Q, B, session events and other messages do not
            // directly modify the displayed order book.
            ++stats_.ignored;
        }

    }, message);
}

const ReplayOrderBook* ReplayEngine::find_book(
    std::uint16_t stock_locate) const {

    const auto found = books_.find(stock_locate);

    if (found == books_.end()) {
        return nullptr;
    }

    return &found->second;
}

}  // namespace apex
