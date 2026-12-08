#include "apex/matching/reference_engine.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>

namespace apex {

SubmitResult ReferenceEngine::submit(const Order& order) {
    SubmitResult result;

    if (!is_valid(order)) {
        result.status = SubmitStatus::RejectedInvalid;
        return result;
    }
    for (const Resting& r : resting_) {
        if (r.order.id == order.id) {
            result.status = SubmitStatus::RejectedDuplicateId;
            return result;
        }
    }

    Order incoming = order;
    const bool is_buy = incoming.side == Side::Buy;
    const bool is_market = incoming.type == OrderType::Market;

    while (incoming.quantity > 0) {
        // Step 1: find the best opposite order by scanning everything.
        // Best = best price; ties broken by earliest arrival.
        std::optional<std::size_t> best;
        for (std::size_t i = 0; i < resting_.size(); ++i) {
            const Resting& candidate = resting_[i];
            if (candidate.order.side == incoming.side) {
                continue;
            }
            if (!best) {
                best = i;
                continue;
            }
            const Resting& current = resting_[*best];
            const bool better_price = is_buy ? candidate.order.price < current.order.price
                                             : candidate.order.price > current.order.price;
            const bool same_price_earlier = candidate.order.price == current.order.price &&
                                            candidate.sequence < current.sequence;
            if (better_price || same_price_earlier) {
                best = i;
            }
        }

        if (!best) {
            break;  // opposite side is empty
        }

        // Step 2: is the incoming order willing to trade at that price?
        Resting& maker = resting_[*best];
        const bool acceptable = is_market || (is_buy ? maker.order.price <= incoming.price
                                                     : maker.order.price >= incoming.price);
        if (!acceptable) {
            break;
        }

        // Step 3: trade at the resting (maker) price.
        const std::uint32_t qty = std::min(incoming.quantity, maker.order.quantity);
        result.trades.push_back(Trade{
            is_buy ? incoming.id : maker.order.id,
            is_buy ? maker.order.id : incoming.id,
            maker.order.price,
            qty,
            incoming.side,
        });
        incoming.quantity -= qty;
        maker.order.quantity -= qty;

        if (maker.order.quantity == 0) {
            resting_.erase(resting_.begin() + static_cast<std::ptrdiff_t>(*best));
        }
    }

    result.filled = order.quantity - incoming.quantity;
    if (incoming.quantity > 0) {
        if (is_market) {
            result.cancelled = incoming.quantity;
        } else {
            resting_.push_back(Resting{incoming, next_sequence_++});
            result.resting = incoming.quantity;
        }
    }
    return result;
}

bool ReferenceEngine::cancel(std::uint64_t order_id) {
    for (auto it = resting_.begin(); it != resting_.end(); ++it) {
        if (it->order.id == order_id) {
            resting_.erase(it);
            return true;
        }
    }
    return false;
}

std::vector<Order> ReferenceEngine::snapshot() const {
    std::vector<Resting> sorted = resting_;
    std::sort(sorted.begin(), sorted.end(), [](const Resting& a, const Resting& b) {
        if (a.order.side != b.order.side) {
            return a.order.side == Side::Buy;  // all bids before all asks
        }
        if (a.order.price != b.order.price) {
            return a.order.side == Side::Buy ? a.order.price > b.order.price   // bids: high first
                                             : a.order.price < b.order.price;  // asks: low first
        }
        return a.sequence < b.sequence;  // same price: earliest first
    });

    std::vector<Order> orders;
    orders.reserve(sorted.size());
    for (const Resting& r : sorted) {
        orders.push_back(r.order);
    }
    return orders;
}

}  // namespace apex
