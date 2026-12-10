#include <gtest/gtest.h>

#include <utility>
#include <vector>

#include "apex/networking/md_feed.hpp"

using namespace apex::networking;

TEST(MdFeedCodec, RoundTrip) {
    const std::vector<uint8_t> payload{1, 2, 3, 4, 5};
    std::vector<uint8_t> buf;
    ASSERT_TRUE(md_encode(0x0102030405060708ULL, 3, payload.data(), payload.size(), buf));
    ASSERT_EQ(buf.size(), kMdHeaderSize + 5);
    EXPECT_EQ(buf[0], 'A');
    EXPECT_EQ(buf[4], 0x01);  // big-endian seq
    EXPECT_EQ(buf[11], 0x08);
    MdPacketView v;
    ASSERT_EQ(md_decode(buf.data(), buf.size(), v), MdDecode::Ok);
    EXPECT_EQ(v.first_seq, 0x0102030405060708ULL);
    EXPECT_EQ(v.count, 3);
    ASSERT_EQ(v.payload_len, 5u);
    EXPECT_EQ(std::vector<uint8_t>(v.payload, v.payload + 5), payload);
}

TEST(MdFeedCodec, RejectsBadInput) {
    std::vector<uint8_t> buf;
    const uint8_t p[2] = {9, 9};
    ASSERT_TRUE(md_encode(1, 1, p, 2, buf));
    MdPacketView v;
    EXPECT_EQ(md_decode(buf.data(), 15, v), MdDecode::TooShort);
    auto bad = buf;
    bad[0] ^= 0xFF;
    EXPECT_EQ(md_decode(bad.data(), bad.size(), v), MdDecode::BadMagic);
    EXPECT_EQ(md_decode(buf.data(), buf.size() - 1, v), MdDecode::BadLength);  // truncated
    auto longer = buf;
    longer.push_back(0);
    EXPECT_EQ(md_decode(longer.data(), longer.size(), v), MdDecode::BadLength);  // trailing bytes
    auto zero = buf;
    zero[12] = 0;
    zero[13] = 0;
    EXPECT_EQ(md_decode(zero.data(), zero.size(), v), MdDecode::BadCount);
    EXPECT_FALSE(md_encode(1, 0, p, 2, buf));
    std::vector<uint8_t> big(kMdMaxPayload + 1);
    EXPECT_FALSE(md_encode(1, 1, big.data(), big.size(), buf));
}

TEST(GapDetector, InOrderAndDuplicate) {
    GapDetector g;
    EXPECT_EQ(g.on_packet(1, 5).event, SeqEvent::InOrder);
    EXPECT_EQ(g.on_packet(6, 1).event, SeqEvent::InOrder);
    EXPECT_EQ(g.next_expected(), 7u);
    EXPECT_EQ(g.on_packet(1, 5).event, SeqEvent::Duplicate);
    EXPECT_EQ(g.on_packet(6, 1).event, SeqEvent::Duplicate);
    EXPECT_EQ(g.next_expected(), 7u);
    EXPECT_TRUE(g.missing().empty());
}

TEST(GapDetector, GapIsRecordedAndFilled) {
    GapDetector g;
    g.on_packet(1, 5);                  // 1..5
    const auto r = g.on_packet(10, 3);  // 10..12, missing 6..9
    EXPECT_EQ(r.event, SeqEvent::Gap);
    EXPECT_EQ(r.gap, (SeqRange{6, 10}));
    EXPECT_EQ(g.next_expected(), 13u);
    ASSERT_EQ(g.missing().size(), 1u);
    EXPECT_EQ(g.on_packet(6, 2).event, SeqEvent::GapFilled);  // 6,7
    ASSERT_EQ(g.missing().size(), 1u);
    EXPECT_EQ(g.missing()[0], (SeqRange{8, 10}));
    EXPECT_EQ(g.on_packet(9, 1).event, SeqEvent::GapFilled);  // 8 remains
    ASSERT_EQ(g.missing().size(), 1u);
    EXPECT_EQ(g.missing()[0], (SeqRange{8, 9}));
    EXPECT_EQ(g.on_packet(8, 1).event, SeqEvent::GapFilled);
    EXPECT_TRUE(g.missing().empty());
    EXPECT_EQ(g.on_packet(8, 1).event, SeqEvent::Duplicate);
}

TEST(GapDetector, PartialOverlapAcceptsOnlyNewPart) {
    GapDetector g;
    g.on_packet(1, 5);                 // next = 6
    const auto r = g.on_packet(4, 5);  // 4..8, new part starts at 6
    EXPECT_EQ(r.event, SeqEvent::PartialOverlap);
    EXPECT_EQ(r.new_from, 6u);
    EXPECT_EQ(g.next_expected(), 9u);
}

TEST(GapDetector, RandomDeliveryNeverLosesTrack) {
    std::vector<std::pair<uint64_t, uint16_t>> pk;
    uint64_t s = 1;
    uint64_t x = 12345;
    auto rnd = [&] {
        x = x * 6364136223846793005ULL + 1442695040888963407ULL;
        return x >> 33;
    };
    while (s <= 400) {
        const uint16_t c = static_cast<uint16_t>(1 + rnd() % 3);
        pk.push_back({s, c});
        s += c;
    }
    const uint64_t end = s;
    auto order = pk;
    for (size_t i = order.size() - 1; i > 0; --i) std::swap(order[i], order[rnd() % (i + 1)]);
    for (size_t i = 0; i < pk.size() / 4; ++i) order.push_back(pk[rnd() % pk.size()]);  // duplicates
    GapDetector g;
    for (auto [a, c] : order) g.on_packet(a, c);
    EXPECT_EQ(g.next_expected(), end);
    EXPECT_TRUE(g.missing().empty());
}

TEST(GapDetector, LateJoinWithDefaultStartRecordsGapFromOne) {
    GapDetector g;
    const auto r = g.on_packet(100, 1);
    EXPECT_EQ(r.event, SeqEvent::Gap);
    EXPECT_EQ(r.gap, (SeqRange{1, 100}));
    EXPECT_EQ(g.next_expected(), 101u);
    ASSERT_EQ(g.missing().size(), 1u);
}

TEST(GapDetector, LateJoinWithExplicitStartHasNoGap) {
    GapDetector g(100);
    EXPECT_EQ(g.on_packet(100, 1).event, SeqEvent::InOrder);
    EXPECT_EQ(g.next_expected(), 101u);
    EXPECT_TRUE(g.missing().empty());
}

TEST(GapDetector, LargeSequenceNumbersWithoutOverflowWork) {
    const uint64_t base = UINT64_MAX - 10;
    GapDetector g(base);
    EXPECT_EQ(g.on_packet(base, 5).event, SeqEvent::InOrder);
    EXPECT_EQ(g.next_expected(), base + 5);
    EXPECT_EQ(g.on_packet(base + 5, 5).event, SeqEvent::InOrder);
    EXPECT_EQ(g.next_expected(), UINT64_MAX);
}

TEST(GapDetector, OverflowingRangeIsRejectedAndStateUnchanged) {
    GapDetector g(UINT64_MAX);
    EXPECT_EQ(g.on_packet(UINT64_MAX, 1).event, SeqEvent::Invalid);
    EXPECT_EQ(g.next_expected(), UINT64_MAX);
    EXPECT_TRUE(g.missing().empty());

    GapDetector h(UINT64_MAX - 10);
    EXPECT_EQ(h.on_packet(UINT64_MAX - 3, 10).event, SeqEvent::Invalid);  // would end past 2^64
    EXPECT_EQ(h.next_expected(), UINT64_MAX - 10);
    EXPECT_TRUE(h.missing().empty());
    EXPECT_EQ(h.on_packet(UINT64_MAX - 10, 10).event, SeqEvent::InOrder);  // exact fit still works
    EXPECT_EQ(h.next_expected(), UINT64_MAX);
}
