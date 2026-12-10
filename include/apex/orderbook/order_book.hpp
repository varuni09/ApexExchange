#pragma once

#include "apex/core/order.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <iosfwd>
#include <list>
#include <map>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace apex {

// One execution between an incoming (aggressor) order and a resting order.
struct Trade {
    std::uint64_t buy_order_id;
    std::uint64_t sell_order_id;
    std::int64_t price;       // always the RESTING order's price
    std::uint32_t quantity;
    Side aggressor;           // side of the incoming order that caused the trade

    bool operator==(const Trade&) const = default;
};

enum class SubmitStatus : std::uint8_t { Accepted, RejectedInvalid, RejectedDuplicateId };

struct SubmitResult {
    SubmitStatus status = SubmitStatus::Accepted;
    std::vector<Trade> trades;
    std::uint32_t filled = 0;     // total quantity traded
    std::uint32_t resting = 0;    // quantity left in the book (limit orders only)
    std::uint32_t cancelled = 0;  // unfilled market-order quantity, discarded
    // Conservation: for accepted orders, filled + resting + cancelled == original quantity.

    bool operator==(const SubmitResult&) const = default;
};

// Outcome of submit() without the trades, used together with a caller-owned trade buffer.
struct SubmitSummary {
    SubmitStatus status = SubmitStatus::Accepted;
    std::uint32_t filled = 0;
    std::uint32_t resting = 0;
    std::uint32_t cancelled = 0;
};

std::string_view to_string(SubmitStatus status);
void print_trade(std::ostream& out, const Trade& trade);

// Single-instrument limit order book with price-time-priority matching.
//
// Matching rules:
//  - An incoming order trades against the best opposite price first,
//    and against the oldest order at that price first (FIFO).
//  - A buy limit trades while best ask <= its price; a sell limit while best bid >= its price.
//  - Market orders trade at any price; their unfilled remainder is cancelled, never rested.
//  - Trades happen at the resting order's price.
//  - Duplicate-id check covers ACTIVE orders only. Session-wide uniqueness is the
//    gateway's job (a later phase).
//  - No self-trade prevention yet.
class OrderBook {
public:
    // `expected_orders` is a capacity hint: the id index is sized up front for that many
    // simultaneously resting orders, so it does not have to rehash while growing.
    // It never limits the book; 0 (the default) means "grow on demand".
    explicit OrderBook(std::size_t expected_orders = 0);

    SubmitResult submit(const Order& order);

    // Same matching as above, but executed trades are APPENDED to `trades` (it is not
    // cleared). A caller that clears and reuses one buffer avoids a heap allocation per order.
    SubmitSummary submit(const Order& order, std::vector<Trade>& trades);

    bool cancel(std::uint64_t order_id);

    std::optional<std::int64_t> best_bid() const;
    std::optional<std::int64_t> best_ask() const;
    std::optional<std::int64_t> spread() const;

    std::size_t order_count() const { return index_.size(); }

    // Every resting order in priority order: bids best-first, then asks best-first.
    // Used to compare this book with the reference engine.
    std::vector<Order> snapshot() const;

    // Verifies the book's internal rules. Returns true if everything is consistent:
    // not crossed, no empty levels, every resting quantity > 0, prices match their level,
    // and the id index agrees exactly with the orders stored in the levels.
    bool check_invariants() const;

    void print(std::ostream& out, std::size_t max_levels = 5) const;

private:
    using Level = std::list<Order>;  // oldest order at the front

    std::map<std::int64_t, Level, std::greater<>> bids_;  // highest price first
    std::map<std::int64_t, Level> asks_;                  // lowest price first

    struct Location {
        Side side;
        std::int64_t price;
        Level::iterator position;
    };
    std::unordered_map<std::uint64_t, Location> index_;

    void rest(const Order& order);  // insert into the book without matching
};

}  // namespace apex
