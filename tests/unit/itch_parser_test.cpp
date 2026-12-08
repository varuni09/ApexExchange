#include "apex/marketdata/itch.hpp"
#include "marketdata/itch_builder.hpp"

#include <gtest/gtest.h>

#include <sstream>
#include <string>
#include <vector>

namespace apex::itch {
namespace {

using apex::testing::ItchBuilder;

constexpr std::uint64_t kTs = 34'200'000'000'123ULL;  // 09:30:00.000000123

// Parses and asserts success, returning the decoded message.
Message parse_ok(const std::vector<std::uint8_t>& bytes) {
    Message message;
    const ParseError error = parse(bytes, message);
    EXPECT_EQ(error, ParseError::None) << to_string(error);
    return message;
}

// ---------- Big-endian helpers ----------

TEST(ItchDecode, BigEndianIntegers) {
    const std::uint8_t two[] = {0x01, 0x02};
    EXPECT_EQ(read_u16(two), 0x0102);

    const std::uint8_t four[] = {0xDE, 0xAD, 0xBE, 0xEF};
    EXPECT_EQ(read_u32(four), 0xDEADBEEFu);

    const std::uint8_t six[] = {0x00, 0x00, 0x00, 0x00, 0x01, 0x00};
    EXPECT_EQ(read_u48(six), 256u);

    const std::uint8_t eight[] = {0x80, 0, 0, 0, 0, 0, 0, 0x01};
    EXPECT_EQ(read_u64(eight), 0x8000000000000001ULL);
}

TEST(ItchDecode, TimestampFormatting) {
    std::ostringstream out;
    print_timestamp(out, kTs);
    EXPECT_EQ(out.str(), "09:30:00.000000123");
}

TEST(ItchDecode, TrimmedSymbol) {
    const Symbol aapl{'A', 'A', 'P', 'L', ' ', ' ', ' ', ' '};
    EXPECT_EQ(trimmed(aapl), "AAPL");
    const Symbol full{'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H'};
    EXPECT_EQ(trimmed(full), "ABCDEFGH");
}

// ---------- Each decoded message type ----------

TEST(ItchParse, SystemEvent) {
    const auto bytes = ItchBuilder{}.header('S', 0, 7, kTs).ch('O').bytes();
    const auto m = std::get<SystemEvent>(parse_ok(bytes));
    EXPECT_EQ(m.header.type, 'S');
    EXPECT_EQ(m.header.tracking_number, 7);
    EXPECT_EQ(m.header.timestamp_ns, kTs);
    EXPECT_EQ(m.event_code, 'O');
}

TEST(ItchParse, StockDirectory) {
    const auto bytes = ItchBuilder{}
                           .header('R', 13, 0, kTs)
                           .alpha("AAPL", 8)
                           .ch('Q')       // market category
                           .ch('N')       // financial status
                           .u32(100)      // round lot size
                           .ch('N')       // round lots only
                           .pad_to(39)    // remaining fields, not decoded
                           .bytes();
    const auto m = std::get<StockDirectory>(parse_ok(bytes));
    EXPECT_EQ(m.header.stock_locate, 13);
    EXPECT_EQ(trimmed(m.stock), "AAPL");
    EXPECT_EQ(m.market_category, 'Q');
    EXPECT_EQ(m.round_lot_size, 100u);
}

TEST(ItchParse, AddOrder) {
    const auto bytes = ItchBuilder{}
                           .header('A', 13, 2, kTs)
                           .u64(123456789)
                           .ch('B')
                           .u32(300)
                           .alpha("AAPL", 8)
                           .u32(2'913'400)  // $291.3400
                           .bytes();
    const auto m = std::get<AddOrder>(parse_ok(bytes));
    EXPECT_EQ(m.order_ref, 123456789u);
    EXPECT_EQ(m.side, Side::Buy);
    EXPECT_EQ(m.shares, 300u);
    EXPECT_EQ(trimmed(m.stock), "AAPL");
    EXPECT_EQ(m.price, 2'913'400u);
    EXPECT_FALSE(m.has_attribution);
}

TEST(ItchParse, AddOrderWithAttribution) {
    const auto bytes = ItchBuilder{}
                           .header('F', 13, 2, kTs)
                           .u64(42)
                           .ch('S')
                           .u32(100)
                           .alpha("MSFT", 8)
                           .u32(1'580'000)
                           .alpha("GSCO", 4)
                           .bytes();
    const auto m = std::get<AddOrder>(parse_ok(bytes));
    EXPECT_EQ(m.side, Side::Sell);
    EXPECT_TRUE(m.has_attribution);
    EXPECT_EQ(std::string(m.attribution.begin(), m.attribution.end()), "GSCO");
}

TEST(ItchParse, OrderExecuted) {
    const auto bytes =
        ItchBuilder{}.header('E', 13, 0, kTs).u64(42).u32(50).u64(9'000'001).bytes();
    const auto m = std::get<OrderExecuted>(parse_ok(bytes));
    EXPECT_EQ(m.order_ref, 42u);
    EXPECT_EQ(m.executed_shares, 50u);
    EXPECT_EQ(m.match_number, 9'000'001u);
}

TEST(ItchParse, OrderExecutedWithPrice) {
    const auto bytes = ItchBuilder{}
                           .header('C', 13, 0, kTs)
                           .u64(42)
                           .u32(50)
                           .u64(9'000'002)
                           .ch('Y')
                           .u32(1'000'100)
                           .bytes();
    const auto m = std::get<OrderExecutedWithPrice>(parse_ok(bytes));
    EXPECT_EQ(m.printable, 'Y');
    EXPECT_EQ(m.execution_price, 1'000'100u);
}

TEST(ItchParse, OrderCancel) {
    const auto bytes = ItchBuilder{}.header('X', 13, 0, kTs).u64(42).u32(25).bytes();
    const auto m = std::get<OrderCancel>(parse_ok(bytes));
    EXPECT_EQ(m.order_ref, 42u);
    EXPECT_EQ(m.cancelled_shares, 25u);
}

TEST(ItchParse, OrderDelete) {
    const auto bytes = ItchBuilder{}.header('D', 13, 0, kTs).u64(42).bytes();
    EXPECT_EQ(std::get<OrderDelete>(parse_ok(bytes)).order_ref, 42u);
}

TEST(ItchParse, OrderReplace) {
    const auto bytes =
        ItchBuilder{}.header('U', 13, 0, kTs).u64(42).u64(43).u32(200).u32(999'900).bytes();
    const auto m = std::get<OrderReplace>(parse_ok(bytes));
    EXPECT_EQ(m.original_order_ref, 42u);
    EXPECT_EQ(m.new_order_ref, 43u);
    EXPECT_EQ(m.shares, 200u);
    EXPECT_EQ(m.price, 999'900u);
}

TEST(ItchParse, NonCrossTrade) {
    const auto bytes = ItchBuilder{}
                           .header('P', 13, 0, kTs)
                           .u64(0)
                           .ch('B')
                           .u32(100)
                           .alpha("AAPL", 8)
                           .u32(2'913'500)
                           .u64(9'000'003)
                           .bytes();
    const auto m = std::get<NonCrossTrade>(parse_ok(bytes));
    EXPECT_EQ(m.shares, 100u);
    EXPECT_EQ(m.price, 2'913'500u);
    EXPECT_EQ(m.match_number, 9'000'003u);
}

TEST(ItchParse, CrossTrade) {
    const auto bytes = ItchBuilder{}
                           .header('Q', 13, 0, kTs)
                           .u64(5'000'000'000ULL)  // > 32 bits: checks the 8-byte share field
                           .alpha("AAPL", 8)
                           .u32(2'913'000)
                           .u64(9'000'004)
                           .ch('O')
                           .bytes();
    const auto m = std::get<CrossTrade>(parse_ok(bytes));
    EXPECT_EQ(m.shares, 5'000'000'000ULL);
    EXPECT_EQ(m.cross_type, 'O');
}

TEST(ItchParse, BrokenTrade) {
    const auto bytes = ItchBuilder{}.header('B', 13, 0, kTs).u64(9'000'004).bytes();
    EXPECT_EQ(std::get<BrokenTrade>(parse_ok(bytes)).match_number, 9'000'004u);
}

TEST(ItchParse, KnownButUndecodedTypeKeepsHeader) {
    const auto bytes = ItchBuilder{}.header('H', 13, 5, kTs).pad_to(25).bytes();
    const auto m = std::get<OtherMessage>(parse_ok(bytes));
    EXPECT_EQ(m.header.type, 'H');
    EXPECT_EQ(m.header.stock_locate, 13);
    EXPECT_EQ(m.header.timestamp_ns, kTs);
}

// ---------- Rejections ----------

TEST(ItchParse, RejectsEmpty) {
    Message m;
    EXPECT_EQ(parse({}, m), ParseError::Empty);
}

TEST(ItchParse, RejectsUnknownType) {
    const auto bytes = ItchBuilder{}.header('Z', 0, 0, 0).bytes();
    Message m;
    EXPECT_EQ(parse(bytes, m), ParseError::UnknownType);
}

TEST(ItchParse, RejectsInvalidAddOrderSide) {
    const auto bytes = ItchBuilder{}
                           .header('A', 13, 0, kTs)
                           .u64(1)
                           .ch('?')
                           .u32(100)
                           .alpha("AAPL", 8)
                           .u32(1'000'000)
                           .bytes();
    Message m;
    EXPECT_EQ(parse(bytes, m), ParseError::InvalidField);
}

// For EVERY known type: one byte short and one byte long must both be rejected.
TEST(ItchParse, RejectsWrongLengthForEveryType) {
    const std::string types = "SRHYLVWKJhAFECXDUPQBINO";
    for (const char type : types) {
        SCOPED_TRACE(std::string("type ") + type);
        const std::size_t length = expected_length(type);
        ASSERT_GT(length, 11u);

        std::vector<std::uint8_t> bytes(length, 0);
        bytes[0] = static_cast<std::uint8_t>(type);
        if (type == 'A' || type == 'F') {
            bytes[19] = 'B';  // valid side, so only the length is wrong below
        }

        Message m;
        EXPECT_EQ(parse(bytes, m), ParseError::None);

        std::vector<std::uint8_t> short_bytes(bytes.begin(), bytes.end() - 1);
        EXPECT_EQ(parse(short_bytes, m), ParseError::WrongLength);

        std::vector<std::uint8_t> long_bytes = bytes;
        long_bytes.push_back(0);
        EXPECT_EQ(parse(long_bytes, m), ParseError::WrongLength);
    }
}

TEST(ItchParse, FailedParseLeavesOutputUnchanged) {
    Message m = OrderDelete{{'D', 1, 2, 3}, 99};
    const auto bad = ItchBuilder{}.header('A', 13, 0, kTs).bytes();  // far too short
    EXPECT_EQ(parse(bad, m), ParseError::WrongLength);
    EXPECT_EQ(std::get<OrderDelete>(m).order_ref, 99u);
}

}  // namespace
}  // namespace apex::itch
