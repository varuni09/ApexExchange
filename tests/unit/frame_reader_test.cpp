#include "apex/marketdata/frame_reader.hpp"
#include "apex/marketdata/itch.hpp"
#include "marketdata/itch_builder.hpp"

#include <gtest/gtest.h>

#include <sstream>
#include <string>
#include <vector>

namespace apex::itch {
namespace {

using apex::testing::append_framed;
using apex::testing::ItchBuilder;

std::istringstream as_stream(const std::vector<std::uint8_t>& bytes) {
    return std::istringstream(std::string(bytes.begin(), bytes.end()));
}

std::vector<std::uint8_t> delete_message(std::uint64_t ref) {
    return ItchBuilder{}.header('D', 1, 0, ref).u64(ref).bytes();
}

TEST(FrameReader, EmptyStreamIsCleanEnd) {
    std::istringstream in("");
    FrameReader reader(in);
    std::span<const std::uint8_t> msg;
    EXPECT_EQ(reader.next(msg), FrameReader::Status::EndOfStream);
}

TEST(FrameReader, ReadsMessagesInOrder) {
    std::vector<std::uint8_t> stream;
    append_framed(stream, delete_message(1));
    append_framed(stream, delete_message(2));
    auto in = as_stream(stream);
    FrameReader reader(in);

    std::span<const std::uint8_t> msg;
    Message parsed;
    for (std::uint64_t expected = 1; expected <= 2; ++expected) {
        ASSERT_EQ(reader.next(msg), FrameReader::Status::Ok);
        ASSERT_EQ(msg.size(), 19u);
        ASSERT_EQ(parse(msg, parsed), ParseError::None);
        EXPECT_EQ(std::get<OrderDelete>(parsed).order_ref, expected);
    }
    EXPECT_EQ(reader.next(msg), FrameReader::Status::EndOfStream);
    EXPECT_EQ(reader.bytes_consumed(), stream.size());
}

TEST(FrameReader, TruncatedLengthPrefix) {
    std::vector<std::uint8_t> stream;
    append_framed(stream, delete_message(1));
    stream.push_back(0x00);  // half of the next length prefix
    auto in = as_stream(stream);
    FrameReader reader(in);

    std::span<const std::uint8_t> msg;
    ASSERT_EQ(reader.next(msg), FrameReader::Status::Ok);
    EXPECT_EQ(reader.next(msg), FrameReader::Status::Truncated);
}

TEST(FrameReader, TruncatedBody) {
    std::vector<std::uint8_t> stream;
    append_framed(stream, delete_message(1));
    stream.pop_back();  // body is one byte short
    auto in = as_stream(stream);
    FrameReader reader(in);

    std::span<const std::uint8_t> msg;
    EXPECT_EQ(reader.next(msg), FrameReader::Status::Truncated);
}

TEST(FrameReader, ZeroLengthFrameIsReturnedAndRejectedByParser) {
    std::vector<std::uint8_t> stream = {0x00, 0x00};
    auto in = as_stream(stream);
    FrameReader reader(in);

    std::span<const std::uint8_t> msg;
    ASSERT_EQ(reader.next(msg), FrameReader::Status::Ok);
    EXPECT_TRUE(msg.empty());
    Message parsed;
    EXPECT_EQ(parse(msg, parsed), ParseError::Empty);
}

// Many messages force frames to straddle the internal buffer boundary,
// exercising the refill-and-compact logic.
TEST(FrameReader, ManyMessagesAcrossBufferRefills) {
    constexpr std::uint64_t kCount = 200'000;  // ~4.2 MB, several 1 MiB refills
    std::vector<std::uint8_t> stream;
    for (std::uint64_t i = 1; i <= kCount; ++i) {
        append_framed(stream, delete_message(i));
    }
    auto in = as_stream(stream);
    FrameReader reader(in);

    std::span<const std::uint8_t> msg;
    Message parsed;
    std::uint64_t expected = 1;
    while (reader.next(msg) == FrameReader::Status::Ok) {
        ASSERT_EQ(parse(msg, parsed), ParseError::None);
        ASSERT_EQ(std::get<OrderDelete>(parsed).order_ref, expected);
        ++expected;
    }
    EXPECT_EQ(expected - 1, kCount);
}

TEST(FrameReader, MaximumLengthFrame) {
    std::vector<std::uint8_t> body(0xFFFF, 0xAB);
    std::vector<std::uint8_t> stream;
    append_framed(stream, body);
    append_framed(stream, delete_message(7));
    auto in = as_stream(stream);
    FrameReader reader(in, /*buffer_size=*/16);  // too small: reader must enlarge it

    std::span<const std::uint8_t> msg;
    ASSERT_EQ(reader.next(msg), FrameReader::Status::Ok);
    EXPECT_EQ(msg.size(), 0xFFFFu);
    ASSERT_EQ(reader.next(msg), FrameReader::Status::Ok);
    EXPECT_EQ(msg.size(), 19u);
}

}  // namespace
}  // namespace apex::itch
