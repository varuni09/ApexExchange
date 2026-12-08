#pragma once

#include "apex/core/order.hpp"
#include "apex/orderbook/order_book.hpp"  // for Trade and SubmitResult

#include <cstdint>
#include <vector>

namespace apex {

// A deliberately simple, slow, "obviously correct" matching engine.
//
// It follows exactly the same rules as OrderBook (see order_book.hpp), but uses
// the most direct implementation possible: one vector of resting orders and a
// linear scan to find the best opposite order every time.
//
// It exists only to check the optimized OrderBook. Never optimize this class:
// its value comes from being easy to read and verify by hand.
class ReferenceEngine {
public:
    SubmitResult submit(const Order& order);
    bool cancel(std::uint64_t order_id);

    // Same format as OrderBook::snapshot(): bids best-first, then asks best-first.
    std::vector<Order> snapshot() const;

private:
    struct Resting {
        Order order;
        std::uint64_t sequence;  // arrival order: smaller = earlier = higher time priority
    };

    std::vector<Resting> resting_;
    std::uint64_t next_sequence_ = 0;
};

}  // namespace apex
