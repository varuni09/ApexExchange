#include <gtest/gtest.h>

#include <map>
#include <set>
#include <vector>

#include "apex/networking/md_feed.hpp"
#include "apex/networking/md_udp.hpp"

using namespace apex::networking;

namespace {

struct Pub {
    uint64_t first;
    uint16_t count;
    std::vector<uint8_t> bytes;
};

// Messages are numbered 1..total_msgs. The payload of a packet is one byte per message (seq & 0xFF).
std::vector<Pub> make_stream(uint64_t total_msgs, uint64_t seed) {
    std::mt19937_64 rng(seed);
    std::vector<Pub> out;
    uint64_t s = 1;
    while (s <= total_msgs) {
        uint16_t c = static_cast<uint16_t>(1 + rng() % 3);
        if (s + c - 1 > total_msgs) c = static_cast<uint16_t>(total_msgs - s + 1);
        std::vector<uint8_t> payload;
        for (uint16_t i = 0; i < c; ++i) payload.push_back(static_cast<uint8_t>((s + i) & 0xFF));
        Pub p{s, c, {}};
        EXPECT_TRUE(md_encode(s, c, payload.data(), payload.size(), p.bytes));
        out.push_back(std::move(p));
        s += c;
    }
    return out;
}

// Receive everything currently deliverable; returns once the socket stays quiet for quiet_ms.
void drain(UdpSocket& rx, GapDetector& gd, std::set<uint64_t>& got, unsigned& bad, int quiet_ms) {
    uint8_t buf[2048];
    for (;;) {
        const ssize_t n = rx.recv_timeout(buf, sizeof buf, quiet_ms);
        if (n <= 0) return;
        MdPacketView v;
        if (md_decode(buf, static_cast<size_t>(n), v) != MdDecode::Ok) { ++bad; continue; }
        const SeqResult r = gd.on_packet(v.first_seq, v.count);
        if (r.event == SeqEvent::Duplicate) continue;
        for (uint16_t i = 0; i < v.count; ++i) {
            const uint64_t seq = v.first_seq + i;
            if (seq < r.new_from && r.event != SeqEvent::GapFilled) continue;
            // payload byte must match the sequence number it claims
            EXPECT_EQ(v.payload[i], static_cast<uint8_t>(seq & 0xFF));
            got.insert(seq);
        }
    }
}

}  // namespace

TEST(MdUdp, LossDuplicationReorderThenRetransmitConverges) {
    constexpr uint64_t kMsgs = 3000;
    UdpSocket rx, tx;
    ASSERT_TRUE(rx.bind_loopback());
    ASSERT_TRUE(tx.bind_loopback());

    const auto stream = make_stream(kMsgs, 7);
    std::map<uint64_t, const Pub*> history;  // sender-side retransmit buffer
    for (const auto& p : stream) history[p.first] = &p;

    FaultInjector inj(/*seed=*/99, /*drop%=*/10, /*dup%=*/5, /*reorder%=*/10);
    GapDetector gd;
    std::set<uint64_t> got;
    unsigned bad = 0;

    size_t sent_in_burst = 0;
    auto send_all = [&](const std::vector<std::vector<uint8_t>>& pk) {
        for (const auto& b : pk) {
            ASSERT_TRUE(tx.send_to_loopback(rx.port(), b.data(), b.size()));
            ++sent_in_burst;
        }
    };
    for (const auto& p : stream) {
        send_all(inj.process(p.bytes));
        if (sent_in_burst >= 40) {  // drain often so the kernel socket buffer never overflows
            drain(rx, gd, got, bad, 5);
            sent_in_burst = 0;
        }
    }
    send_all(inj.flush());
    drain(rx, gd, got, bad, 50);

    EXPECT_GT(inj.dropped, 0u);
    EXPECT_GT(inj.duplicated, 0u);
    EXPECT_GT(inj.reordered, 0u);
    EXPECT_EQ(bad, 0u);

    // Invariant before repair: every message was either received or is accounted for as missing.
    std::vector<SeqRange> missing = gd.missing();
    if (gd.next_expected() <= kMsgs) missing.push_back({gd.next_expected(), kMsgs + 1});  // lost tail
    for (uint64_t s = 1; s <= kMsgs; ++s) {
        bool accounted = got.count(s) != 0;
        for (const auto& r : missing) accounted = accounted || (s >= r.begin && s < r.end);
        ASSERT_TRUE(accounted) << "seq " << s << " neither received nor reported missing";
    }
    ASSERT_FALSE(missing.empty());

    // Repair: the receiver asks for each missing range; the sender resends the covering packets (no faults).
    for (const auto& r : missing) {
        auto it = history.upper_bound(r.begin);
        if (it != history.begin()) --it;  // packet that may start before r.begin
        for (; it != history.end() && it->first < r.end; ++it) {
            const auto& b = it->second->bytes;
            ASSERT_TRUE(tx.send_to_loopback(rx.port(), b.data(), b.size()));
        }
        drain(rx, gd, got, bad, 5);
    }
    drain(rx, gd, got, bad, 50);

    EXPECT_EQ(got.size(), kMsgs);
    for (uint64_t s = 1; s <= kMsgs; ++s) ASSERT_TRUE(got.count(s)) << "missing after repair: " << s;
    EXPECT_TRUE(gd.missing().empty());
    EXPECT_EQ(gd.next_expected(), kMsgs + 1);
}
