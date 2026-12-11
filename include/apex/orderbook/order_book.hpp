#pragma once

#include "apex/core/order.hpp"
#include "apex/memory/free_list_nodes.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <iosfwd>
#include <list>
#include <map>
#include <memory>
#include <memory_resource>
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

// How the book's container nodes (list node, map node, hash node) are allocated.
// The matching logic is identical for every policy; only where node memory comes from differs.
struct StdNodes {
    // Plain std::allocator: every node is a separate operator new / operator delete call.
    struct Resource {};
    template <class T>
    using Allocator = std::allocator<T>;
    template <class T>
    static Allocator<T> allocator(Resource&) { return Allocator<T>(); }
};

struct PooledNodes {
    // One pool owned by the book. Nodes of the same size are carved out of shared chunks and
    // recycled through free lists, so a node allocation does not call operator new.
    using Resource = std::pmr::unsynchronized_pool_resource;
    template <class T>
    using Allocator = std::pmr::polymorphic_allocator<T>;
    template <class T>
    static Allocator<T> allocator(Resource& resource) { return Allocator<T>(&resource); }
};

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
template <class Nodes>
class BasicOrderBook {
public:
    // `expected_orders` is a capacity hint: the id index is sized up front for that many
    // simultaneously resting orders, so it does not have to rehash while growing.
    // It never limits the book; 0 (the default) means "grow on demand".
    explicit BasicOrderBook(std::size_t expected_orders = 0);

    SubmitResult submit(const Order& order);

    // Same matching as above, but executed trades are APPENDED to `trades` (it is not
    // cleared). A caller that clears and reuses one buffer avoids a heap allocation per order.
    SubmitSummary submit(const Order& order, std::vector<Trade>& trades);

    bool cancel(std::uint64_t order_id);

    // Reduce resting quantity without losing FIFO position. Zero cancels the order.
    // An absent ID or an attempted increase returns false without mutation.
    bool reduce_quantity(std::uint64_t order_id, std::uint32_t remaining) {
        auto it = index_.find(order_id);
        if (it == index_.end() || remaining > it->second.position->quantity) return false;
        if (remaining == 0) return cancel(order_id);
        it->second.position->quantity = remaining;
        return true;
    }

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
    // Declared first, so it is constructed before the containers that use it and
    // destroyed after them. (The book is therefore not movable when the resource is a pool.)
    typename Nodes::Resource resource_;

    using Level = std::list<Order, typename Nodes::template Allocator<Order>>;  // oldest at front

    template <class K, class V, class Compare>
    using NodeMap = std::map<K, V, Compare,
                             typename Nodes::template Allocator<std::pair<const K, V>>>;

    NodeMap<std::int64_t, Level, std::greater<>> bids_;  // highest price first
    NodeMap<std::int64_t, Level, std::less<std::int64_t>> asks_;  // lowest price first

    struct Location {
        Side side;
        std::int64_t price;
        typename Level::iterator position;
    };
    std::unordered_map<std::uint64_t, Location, std::hash<std::uint64_t>,
                       std::equal_to<std::uint64_t>,
                       typename Nodes::template Allocator<
                           std::pair<const std::uint64_t, Location>>>
        index_;

    void rest(const Order& order);  // insert into the book without matching
};

// The original book: standard allocation. Existing code keeps using this name unchanged.
using OrderBook = BasicOrderBook<StdNodes>;
// Same book with pooled node allocation (Experiment 005).
using PooledOrderBook = BasicOrderBook<PooledNodes>;
// Same book with a non-virtual free-list node pool (Experiment 006).
using FreeListOrderBook = BasicOrderBook<FreeListNodes>;
// Same, but each pool chunk's pages are written when the chunk is allocated (Experiment 006b).
using FreeListTouchedOrderBook = BasicOrderBook<FreeListTouchedNodes>;

}  // namespace apex
