#include <gtest/gtest.h>

#include <set>
#include <vector>

#include "apex/networking/md_session.hpp"
#include "apex/networking/md_udp.hpp"

using namespace apex::networking;

TEST(MdControl, RoundTripAndValidation) {
    std::vector<uint8_t> b;
    ctl_encode(CtlType::RetransRequest, 10, 20, b);
    ASSERT_EQ(b.size(), kCtlSize);
    CtlMsg m;
    ASSERT_EQ(ctl_decode(b.data(), b.size(), m), CtlDecode::Ok);
    EXPECT_EQ(m.type, CtlType::RetransRequest);
    EXPECT_EQ(m.a, 10u);
    EXPECT_EQ(m.b, 20u);

    EXPECT_EQ(ctl_decode(b.data(), 23, m), CtlDecode::TooShort);
    auto longer = b;
    longer.push_back(0);
    EXPECT_EQ(ctl_decode(longer.data(), longer.size(), m), CtlDecode::BadLength);
    auto bad = b;
    bad[0] ^= 1;
    EXPECT_EQ(ctl_decode(bad.data(), bad.size(), m), CtlDecode::BadMagic);
    bad = b;
    bad[4] = 9;
    EXPECT_EQ(ctl_decode(bad.data(), bad.size(), m), CtlDecode::BadType);

    ctl_encode(CtlType::RetransRequest, 20, 20, b);  // empty range
    EXPECT_EQ(ctl_decode(b.data(), b.size(), m), CtlDecode::BadRange);
    ctl_encode(CtlType::RetransRequest, 30, 20, b);  // inverted
    EXPECT_EQ(ctl_decode(b.data(), b.size(), m), CtlDecode::BadRange);
    ctl_encode(CtlType::RetransRequest, 1, 1 + kMaxRetransRange + 1, b);  // too large
    EXPECT_EQ(ctl_decode(b.data(), b.size(), m), CtlDecode::BadRange);
    ctl_encode(CtlType::RetransRequest, 1, 1 + kMaxRetransRange, b);  // exactly the limit
    EXPECT_EQ(ctl_decode(b.data(), b.size(), m), CtlDecode::Ok);
}

TEST(MdSession, PublisherEvictionReportsIncomplete) {
    Publisher pub(10);
    const uint8_t p = 1;
    for (int i = 0; i < 50; ++i) ASSERT_FALSE(pub.publish(&p, 1, 1).empty());  // seq 1..50, keeps 41..50
    bool complete = true;
    EXPECT_TRUE(pub.retransmit(1, 5, complete).empty());
    EXPECT_FALSE(complete);
    auto r = pub.retransmit(45, 48, complete);
    EXPECT_TRUE(complete);
    EXPECT_EQ(r.size(), 3u);
    r = pub.retransmit(40, 43, complete);  // 40 evicted, 41..42 available
    EXPECT_FALSE(complete);
    EXPECT_EQ(r.size(), 2u);
    r = pub.retransmit(48, 1000, complete);  // clamped to what was published
    EXPECT_TRUE(complete);
    EXPECT_EQ(r.size(), 3u);
}

TEST(MdSession, SubscriberLearnsLostTailFromHeartbeat) {
    Publisher pub(100);
    Subscriber sub;
    const uint8_t p[2] = {1, 2};
    auto a = pub.publish(p, 2, 2);  // 1,2
    pub.publish(p, 2, 2);           // 3,4 (lost)
    pub.publish(p, 2, 2);           // 5,6 (lost)
    EXPECT_TRUE(sub.on_datagram(a.data(), a.size()).deliver);
    EXPECT_TRUE(sub.complete());  // does not know about 3..6 yet
    auto hb = pub.heartbeat();
    EXPECT_EQ(sub.on_datagram(hb.data(), hb.size()).kind, SubKind::Heartbeat);
    ASSERT_EQ(sub.outstanding().size(), 1u);
    EXPECT_EQ(sub.outstanding()[0], (SeqRange{3, 7}));
    EXPECT_FALSE(sub.complete());
}

TEST(MdSession, SubscriberRejectsGarbage) {
    Subscriber sub;
    const uint8_t junk[3] = {1, 2, 3};
    EXPECT_EQ(sub.on_datagram(junk, 3).kind, SubKind::Bad);
    uint8_t big[64] = {};
    EXPECT_EQ(sub.on_datagram(big, sizeof big).kind, SubKind::Bad);
    EXPECT_TRUE(sub.complete());
}

TEST(MdSession, SplitRange) {
    const auto v = split_range({1, 451}, 200);
    ASSERT_EQ(v.size(), 3u);
    EXPECT_EQ(v[0], (SeqRange{1, 201}));
    EXPECT_EQ(v[2], (SeqRange{401, 451}));
}

namespace {

void pump_subscriber(UdpSocket& srx, Subscriber& sub, std::set<uint64_t>& got, int quiet_ms) {
    uint8_t buf[2048];
    for (;;) {
        const ssize_t n = srx.recv_timeout(buf, sizeof buf, quiet_ms);
        if (n <= 0) return;
        const SubEvent ev = sub.on_datagram(buf, static_cast<size_t>(n));
        if (ev.kind != SubKind::Data || !ev.deliver) continue;
        for (uint16_t i = ev.skip; i < ev.pkt.count; ++i) {
            const uint64_t seq = ev.pkt.first_seq + i;
            EXPECT_EQ(ev.pkt.payload[i], static_cast<uint8_t>(seq & 0xFF));
            got.insert(seq);
        }
    }
}

}  // namespace

TEST(MdSession, UdpRecoveryViaHeartbeatAndRetransmitRequests) {
    constexpr uint64_t kMsgs = 3000;
    UdpSocket pub_sock, sub_sock;
    ASSERT_TRUE(pub_sock.bind_loopback());
    ASSERT_TRUE(sub_sock.bind_loopback());

    Publisher pub(100000);
    Subscriber sub;
    std::set<uint64_t> got;
    FaultInjector inj_data(99, 10, 5, 10);
    FaultInjector inj_back(5, 10, 5, 10);  // lossy path for heartbeats and retransmits
    FaultInjector inj_req(6, 10, 5, 10);   // lossy path for requests (subscriber -> publisher)

    auto send_to_sub = [&](const std::vector<std::vector<uint8_t>>& pk) {
        for (const auto& b : pk) ASSERT_TRUE(pub_sock.send_to_loopback(sub_sock.port(), b.data(), b.size()));
    };

    std::mt19937_64 rng(7);
    uint64_t published = 0;
    size_t burst = 0;
    while (published < kMsgs) {
        uint16_t c = static_cast<uint16_t>(1 + rng() % 3);
        if (published + c > kMsgs) c = static_cast<uint16_t>(kMsgs - published);
        std::vector<uint8_t> payload;
        for (uint16_t i = 0; i < c; ++i) payload.push_back(static_cast<uint8_t>((published + 1 + i) & 0xFF));
        const auto bytes = pub.publish(payload.data(), payload.size(), c);
        ASSERT_FALSE(bytes.empty());
        published += c;
        const auto out = inj_data.process(bytes);
        send_to_sub(out);
        burst += out.size();
        if (burst >= 40) {
            pump_subscriber(sub_sock, sub, got, 5);
            burst = 0;
        }
    }
    send_to_sub(inj_data.flush());
    pump_subscriber(sub_sock, sub, got, 50);
    ASSERT_EQ(pub.next_seq(), kMsgs + 1);
    EXPECT_GT(inj_data.dropped, 0u);

    int rounds = 0;
    unsigned requests_sent = 0, requests_served = 0, bad_ctl = 0;
    for (; rounds < 40 && !(sub.complete() && got.size() == kMsgs); ++rounds) {
        send_to_sub(inj_back.process(pub.heartbeat()));  // periodic heartbeat, lossy
        send_to_sub(inj_back.flush());
        pump_subscriber(sub_sock, sub, got, 5);

        for (const SeqRange& r : sub.outstanding())
            for (const SeqRange& c : split_range(r, 200)) {
                std::vector<uint8_t> req;
                ctl_encode(CtlType::RetransRequest, c.begin, c.end, req);
                for (const auto& b : inj_req.process(req)) {
                    ASSERT_TRUE(sub_sock.send_to_loopback(pub_sock.port(), b.data(), b.size()));
                    ++requests_sent;
                }
            }
        for (const auto& b : inj_req.flush()) sub_sock.send_to_loopback(pub_sock.port(), b.data(), b.size());

        uint8_t buf[256];
        for (;;) {  // publisher services requests
            const ssize_t n = pub_sock.recv_timeout(buf, sizeof buf, 5);
            if (n <= 0) break;
            CtlMsg m;
            if (ctl_decode(buf, static_cast<size_t>(n), m) != CtlDecode::Ok || m.type != CtlType::RetransRequest) {
                ++bad_ctl;
                continue;
            }
            bool complete = false;
            for (const auto& pk : pub.retransmit(m.a, m.b, complete)) send_to_sub(inj_back.process(pk));
            send_to_sub(inj_back.flush());
            EXPECT_TRUE(complete);
            ++requests_served;
        }
        pump_subscriber(sub_sock, sub, got, 5);
    }

    EXPECT_EQ(bad_ctl, 0u);
    EXPECT_GT(requests_sent, 0u);
    EXPECT_GT(requests_served, 0u);
    EXPECT_LT(rounds, 40) << "did not converge";
    EXPECT_EQ(got.size(), kMsgs);
    for (uint64_t s = 1; s <= kMsgs; ++s) ASSERT_TRUE(got.count(s)) << "missing seq " << s;
    EXPECT_TRUE(sub.complete());
    EXPECT_EQ(sub.next_expected(), kMsgs + 1);
}

TEST(MdSession, SubscriberTreatsOverflowingSequenceRangeAsBadAndKeepsState) {
    Subscriber sub;
    const uint8_t p = 7;
    std::vector<uint8_t> d;
    ASSERT_TRUE(md_encode(UINT64_MAX, 1, &p, 1, d));  // first_seq + count overflows uint64
    const SubEvent ev = sub.on_datagram(d.data(), d.size());
    EXPECT_EQ(ev.kind, SubKind::Bad);
    EXPECT_FALSE(ev.deliver);
    EXPECT_EQ(sub.next_expected(), 1u);
    EXPECT_TRUE(sub.complete());
    EXPECT_TRUE(sub.outstanding().empty());  // no retransmit request is triggered

    // A normal packet afterwards is still accepted.
    std::vector<uint8_t> ok;
    ASSERT_TRUE(md_encode(1, 1, &p, 1, ok));
    EXPECT_TRUE(sub.on_datagram(ok.data(), ok.size()).deliver);
    EXPECT_EQ(sub.next_expected(), 2u);
}
