#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "apex/core/order.hpp"
#include "apex/orderbook/order_book.hpp"
#include "apex/persistence/journal.hpp"

namespace apex::persistence {

inline constexpr uint16_t kTypeNewOrder = 1;
inline constexpr uint16_t kTypeCancel = 2;
inline constexpr size_t kNewOrderSize = 22;  // id 8, side 1, type 1, price 8, qty 4
inline constexpr size_t kCancelSize = 8;

namespace detail {
inline void put(std::vector<uint8_t>& v, uint64_t x, int bytes) {
    for (int i = 0; i < bytes; ++i) v.push_back(static_cast<uint8_t>((x >> (8 * i)) & 0xFF));
}
inline uint64_t get(const uint8_t* p, int bytes) {
    uint64_t x = 0;
    for (int i = bytes - 1; i >= 0; --i) x = (x << 8) | p[i];
    return x;
}
}  // namespace detail

inline std::vector<uint8_t> encode_new_order(const Order& o) {
    std::vector<uint8_t> v;
    v.reserve(kNewOrderSize);
    detail::put(v, o.id, 8);
    detail::put(v, static_cast<uint8_t>(o.side), 1);
    detail::put(v, static_cast<uint8_t>(o.type), 1);
    detail::put(v, static_cast<uint64_t>(o.price), 8);
    detail::put(v, o.quantity, 4);
    return v;
}

inline std::vector<uint8_t> encode_cancel(uint64_t id) {
    std::vector<uint8_t> v;
    detail::put(v, id, 8);
    return v;
}

// Applies one journal record to a book. Returns false if the record is not a well-formed command.
inline bool apply_record(OrderBook& book, const Record& rec, std::vector<Trade>& trades) {
    const uint8_t* p = rec.payload.data();
    if (rec.type == kTypeNewOrder && rec.payload.size() == kNewOrderSize) {
        const uint8_t side = p[8], type = p[9];
        if (side > 1 || type > 1) return false;
        Order o{detail::get(p, 8), static_cast<Side>(side), static_cast<OrderType>(type),
                static_cast<int64_t>(detail::get(p + 10, 8)),
                static_cast<uint32_t>(detail::get(p + 18, 4))};
        book.submit(o, trades);
        return true;
    }
    if (rec.type == kTypeCancel && rec.payload.size() == kCancelSize) {
        book.cancel(detail::get(p, 8));
        return true;
    }
    return false;
}

}  // namespace apex::persistence
