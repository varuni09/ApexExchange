#pragma once

// Nasdaq TotalView-ITCH 5.0 message decoding.
//
// Source of truth: Nasdaq TotalView-ITCH 5.0 specification
// https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/NQTVITCHspecification.pdf
//
// All integers on the wire are big-endian. Prices are 4-byte integers with
// 4 implied decimal places, which is exactly ApexExchange's tick convention.
// Timestamps are 6-byte integers: nanoseconds since midnight.
//
// See docs/protocols/itch50.md for which message types are decoded.

#include "apex/core/order.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <span>
#include <string_view>
#include <variant>

namespace apex::itch {

// ---------- Big-endian decoding ----------
// Built from shifts, so the result is correct on any CPU, whatever its own byte order.

inline std::uint16_t read_u16(const std::uint8_t* p) {
    return static_cast<std::uint16_t>((p[0] << 8) | p[1]);
}

inline std::uint32_t read_u32(const std::uint8_t* p) {
    return (std::uint32_t{p[0]} << 24) | (std::uint32_t{p[1]} << 16) |
           (std::uint32_t{p[2]} << 8) | std::uint32_t{p[3]};
}

inline std::uint64_t read_u48(const std::uint8_t* p) {
    std::uint64_t value = 0;
    for (int i = 0; i < 6; ++i) {
        value = (value << 8) | p[i];
    }
    return value;
}

inline std::uint64_t read_u64(const std::uint8_t* p) {
    std::uint64_t value = 0;
    for (int i = 0; i < 8; ++i) {
        value = (value << 8) | p[i];
    }
    return value;
}

// ---------- Message types ----------

using Symbol = std::array<char, 8>;  // ASCII, right-padded with spaces

// Symbol without trailing spaces. The view points into `symbol`.
std::string_view trimmed(const Symbol& symbol);

// Fields common to every ITCH 5.0 message (bytes 0-10).
struct Header {
    char type;
    std::uint16_t stock_locate;     // per-day numeric id of the stock (0 = not stock-specific)
    std::uint16_t tracking_number;
    std::uint64_t timestamp_ns;     // nanoseconds since midnight
};

struct SystemEvent {                // 'S', 12 bytes
    Header header;
    char event_code;                // 'O','S','Q','M','E','C' (see spec)
};

struct StockDirectory {             // 'R', 39 bytes (selected fields decoded)
    Header header;
    Symbol stock;
    char market_category;
    char financial_status;
    std::uint32_t round_lot_size;
    char round_lots_only;
};

struct AddOrder {                   // 'A' 36 bytes, or 'F' 40 bytes (with attribution)
    Header header;
    std::uint64_t order_ref;
    Side side;
    std::uint32_t shares;
    Symbol stock;
    std::uint32_t price;            // 4 implied decimals
    bool has_attribution;           // true for 'F'
    std::array<char, 4> attribution;
};

struct OrderExecuted {              // 'E', 31 bytes
    Header header;
    std::uint64_t order_ref;
    std::uint32_t executed_shares;
    std::uint64_t match_number;
};

struct OrderExecutedWithPrice {     // 'C', 36 bytes
    Header header;
    std::uint64_t order_ref;
    std::uint32_t executed_shares;
    std::uint64_t match_number;
    char printable;
    std::uint32_t execution_price;
};

struct OrderCancel {                // 'X', 23 bytes: partial cancel
    Header header;
    std::uint64_t order_ref;
    std::uint32_t cancelled_shares;
};

struct OrderDelete {                // 'D', 19 bytes: remove the whole order
    Header header;
    std::uint64_t order_ref;
};

struct OrderReplace {               // 'U', 35 bytes
    Header header;
    std::uint64_t original_order_ref;
    std::uint64_t new_order_ref;
    std::uint32_t shares;
    std::uint32_t price;
};

struct NonCrossTrade {              // 'P', 44 bytes: execution of a NON-displayed order
    Header header;
    std::uint64_t order_ref;
    char side_indicator;            // kept raw; see docs/protocols/itch50.md
    std::uint32_t shares;
    Symbol stock;
    std::uint32_t price;
    std::uint64_t match_number;
};

struct CrossTrade {                 // 'Q', 40 bytes
    Header header;
    std::uint64_t shares;           // 8 bytes on the wire
    Symbol stock;
    std::uint32_t cross_price;
    std::uint64_t match_number;
    char cross_type;
};

struct BrokenTrade {                // 'B', 19 bytes
    Header header;
    std::uint64_t match_number;
};

// A valid, length-checked message whose body we deliberately do not decode yet
// (H, Y, L, V, W, K, J, h, I, N, O).
struct OtherMessage {
    Header header;
};

using Message = std::variant<SystemEvent, StockDirectory, AddOrder, OrderExecuted,
                             OrderExecutedWithPrice, OrderCancel, OrderDelete, OrderReplace,
                             NonCrossTrade, CrossTrade, BrokenTrade, OtherMessage>;

// ---------- Parsing ----------

enum class ParseError : std::uint8_t {
    None,
    Empty,         // zero-length message
    UnknownType,   // first byte is not an ITCH 5.0 message type
    WrongLength,   // length differs from the spec length for this type
    InvalidField,  // e.g. Add Order side that is neither 'B' nor 'S'
};

std::string_view to_string(ParseError error);

// Spec length in bytes for a message type, or 0 if the type is unknown.
std::size_t expected_length(char type);

// Human-readable name of a message type, e.g. 'A' -> "Add Order".
std::string_view message_name(char type);

// Decodes exactly one message. `bytes` must be the whole message (no length prefix).
// On success returns ParseError::None and writes `out`. On failure `out` is unchanged.
// Never reads outside `bytes`.
ParseError parse(std::span<const std::uint8_t> bytes, Message& out);

// Writes nanoseconds-since-midnight as HH:MM:SS.nnnnnnnnn
void print_timestamp(std::ostream& out, std::uint64_t timestamp_ns);

}  // namespace apex::itch
