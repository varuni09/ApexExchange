#include "apex/marketdata/itch.hpp"

#include <algorithm>
#include <iomanip>
#include <ostream>

namespace apex::itch {

std::string_view trimmed(const Symbol& symbol) {
    std::size_t length = symbol.size();
    while (length > 0 && symbol[length - 1] == ' ') {
        --length;
    }
    return {symbol.data(), length};
}

std::string_view to_string(ParseError error) {
    switch (error) {
        case ParseError::None:         return "none";
        case ParseError::Empty:        return "empty message";
        case ParseError::UnknownType:  return "unknown message type";
        case ParseError::WrongLength:  return "wrong length for type";
        case ParseError::InvalidField: return "invalid field value";
    }
    return "unknown";
}

std::size_t expected_length(char type) {
    switch (type) {
        case 'S': return 12;  // System Event
        case 'R': return 39;  // Stock Directory
        case 'H': return 25;  // Stock Trading Action
        case 'Y': return 20;  // Reg SHO Restriction
        case 'L': return 26;  // Market Participant Position
        case 'V': return 35;  // MWCB Decline Level
        case 'W': return 12;  // MWCB Status
        case 'K': return 28;  // IPO Quoting Period Update
        case 'J': return 35;  // LULD Auction Collar
        case 'h': return 21;  // Operational Halt
        case 'A': return 36;  // Add Order
        case 'F': return 40;  // Add Order with MPID Attribution
        case 'E': return 31;  // Order Executed
        case 'C': return 36;  // Order Executed With Price
        case 'X': return 23;  // Order Cancel
        case 'D': return 19;  // Order Delete
        case 'U': return 35;  // Order Replace
        case 'P': return 44;  // Trade (non-cross)
        case 'Q': return 40;  // Cross Trade
        case 'B': return 19;  // Broken Trade
        case 'I': return 50;  // Net Order Imbalance Indicator
        case 'N': return 20;  // Retail Price Improvement Indicator
        case 'O': return 48;  // Direct Listing with Capital Raise Price Discovery
        default:  return 0;
    }
}

std::string_view message_name(char type) {
    switch (type) {
        case 'S': return "System Event";
        case 'R': return "Stock Directory";
        case 'H': return "Stock Trading Action";
        case 'Y': return "Reg SHO Restriction";
        case 'L': return "Market Participant Position";
        case 'V': return "MWCB Decline Level";
        case 'W': return "MWCB Status";
        case 'K': return "IPO Quoting Period Update";
        case 'J': return "LULD Auction Collar";
        case 'h': return "Operational Halt";
        case 'A': return "Add Order";
        case 'F': return "Add Order (MPID)";
        case 'E': return "Order Executed";
        case 'C': return "Order Executed With Price";
        case 'X': return "Order Cancel";
        case 'D': return "Order Delete";
        case 'U': return "Order Replace";
        case 'P': return "Trade (non-cross)";
        case 'Q': return "Cross Trade";
        case 'B': return "Broken Trade";
        case 'I': return "Net Order Imbalance";
        case 'N': return "Retail Price Improvement";
        case 'O': return "DLCR Price Discovery";
        default:  return "Unknown";
    }
}

namespace {

Header read_header(const std::uint8_t* p) {
    return Header{
        static_cast<char>(p[0]),
        read_u16(p + 1),
        read_u16(p + 3),
        read_u48(p + 5),
    };
}

Symbol read_symbol(const std::uint8_t* p) {
    Symbol symbol{};
    std::copy(p, p + 8, symbol.begin());
    return symbol;
}

}  // namespace

ParseError parse(std::span<const std::uint8_t> bytes, Message& out) {
    if (bytes.empty()) {
        return ParseError::Empty;
    }
    const char type = static_cast<char>(bytes[0]);
    const std::size_t length = expected_length(type);
    if (length == 0) {
        return ParseError::UnknownType;
    }
    if (bytes.size() != length) {
        return ParseError::WrongLength;
    }

    // From here on, every offset below is < length == bytes.size(): reads are in bounds.
    const std::uint8_t* p = bytes.data();
    const Header header = read_header(p);

    switch (type) {
        case 'S':
            out = SystemEvent{header, static_cast<char>(p[11])};
            return ParseError::None;

        case 'R':
            out = StockDirectory{header, read_symbol(p + 11), static_cast<char>(p[19]),
                                 static_cast<char>(p[20]), read_u32(p + 21),
                                 static_cast<char>(p[25])};
            return ParseError::None;

        case 'A':
        case 'F': {
            const char side = static_cast<char>(p[19]);
            if (side != 'B' && side != 'S') {
                return ParseError::InvalidField;
            }
            AddOrder add{header, read_u64(p + 11), side == 'B' ? Side::Buy : Side::Sell,
                         read_u32(p + 20), read_symbol(p + 24), read_u32(p + 32),
                         type == 'F', {' ', ' ', ' ', ' '}};
            if (type == 'F') {
                std::copy(p + 36, p + 40, add.attribution.begin());
            }
            out = add;
            return ParseError::None;
        }

        case 'E':
            out = OrderExecuted{header, read_u64(p + 11), read_u32(p + 19), read_u64(p + 23)};
            return ParseError::None;

        case 'C':
            out = OrderExecutedWithPrice{header, read_u64(p + 11), read_u32(p + 19),
                                         read_u64(p + 23), static_cast<char>(p[31]),
                                         read_u32(p + 32)};
            return ParseError::None;

        case 'X':
            out = OrderCancel{header, read_u64(p + 11), read_u32(p + 19)};
            return ParseError::None;

        case 'D':
            out = OrderDelete{header, read_u64(p + 11)};
            return ParseError::None;

        case 'U':
            out = OrderReplace{header, read_u64(p + 11), read_u64(p + 19), read_u32(p + 27),
                               read_u32(p + 31)};
            return ParseError::None;

        case 'P':
            out = NonCrossTrade{header, read_u64(p + 11), static_cast<char>(p[19]),
                                read_u32(p + 20), read_symbol(p + 24), read_u32(p + 32),
                                read_u64(p + 36)};
            return ParseError::None;

        case 'Q':
            out = CrossTrade{header, read_u64(p + 11), read_symbol(p + 19), read_u32(p + 27),
                             read_u64(p + 31), static_cast<char>(p[39])};
            return ParseError::None;

        case 'B':
            out = BrokenTrade{header, read_u64(p + 11)};
            return ParseError::None;

        default:
            out = OtherMessage{header};  // known type, length checked, body not decoded
            return ParseError::None;
    }
}

void print_timestamp(std::ostream& out, std::uint64_t timestamp_ns) {
    const std::uint64_t total_seconds = timestamp_ns / 1'000'000'000;
    const std::uint64_t nanos = timestamp_ns % 1'000'000'000;
    const char previous_fill = out.fill('0');
    out << std::setw(2) << total_seconds / 3600 << ':' << std::setw(2) << (total_seconds / 60) % 60
        << ':' << std::setw(2) << total_seconds % 60 << '.' << std::setw(9) << nanos;
    out.fill(previous_fill);
}

}  // namespace apex::itch
