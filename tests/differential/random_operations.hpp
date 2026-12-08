#pragma once

#include "apex/core/order.hpp"

#include <cstdint>
#include <random>

namespace apex::testing {

struct Operation {
    enum class Kind : std::uint8_t { Submit, Cancel };
    Kind kind;
    Order order;              // used when kind == Submit
    std::uint64_t cancel_id;  // used when kind == Cancel
};

// Generates a reproducible stream of random operations from a seed.
//
// std::mt19937_64 produces the same numbers on every platform (the C++ standard
// fixes its algorithm). std::uniform_int_distribution does NOT: its output can
// differ between standard libraries. So we use plain modulo instead, which keeps
// a given seed reproducible everywhere. (Modulo is very slightly biased; that
// doesn't matter for testing.)
class RandomOperations {
public:
    explicit RandomOperations(std::uint64_t seed) : rng_(seed) {}

    Operation next() {
        const std::uint64_t roll = below(100);

        if (roll < 20) {  // 20%: cancel a random id (may be active, filled, or never used)
            return {Operation::Kind::Cancel, {}, 1 + below(next_id_ + 5)};
        }

        Order order{};
        order.side = below(2) == 0 ? Side::Buy : Side::Sell;
        order.id = next_id_++;

        if (roll < 30) {  // 10%: market order
            order.type = OrderType::Market;
            order.price = 0;
            order.quantity = static_cast<std::uint32_t>(1 + below(300));
        } else {          // 70%: limit order near $100.00, so orders cross often
            order.type = OrderType::Limit;
            const auto offset = static_cast<std::int64_t>(below(41)) - 20;  // -20..+20
            order.price = 1'000'000 + offset * 100;                         // $99.80..$100.20
            order.quantity = static_cast<std::uint32_t>(1 + below(500));
        }

        if (roll >= 95) {  // 5%: reuse an old id (active ones must be rejected)
            order.id = 1 + below(next_id_ - 1);
        } else if (roll >= 92) {  // 3%: make the order invalid in some way
            switch (below(3)) {
                case 0: order.quantity = 0; break;
                case 1: order.id = 0; break;
                default:
                    order.price = (order.type == OrderType::Market) ? 1'000'000 : 0;
                    break;
            }
        }
        return {Operation::Kind::Submit, order, 0};
    }

private:
    std::uint64_t below(std::uint64_t n) { return rng_() % n; }

    std::mt19937_64 rng_;
    std::uint64_t next_id_ = 1;
};

}  // namespace apex::testing
