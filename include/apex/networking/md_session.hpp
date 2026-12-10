#pragma once
// Market-data session layer: control messages (heartbeat, retransmit request), a Publisher with a
// bounded retransmit history, and a Subscriber that tracks gaps. Pure logic, no sockets.
//
// Control packet (24 bytes, big-endian): u32 magic 'APXC' | u8 type | u8[3] reserved | u64 a | u64 b
//   Heartbeat (type 1):       a = next sequence number the publisher will assign (b unused)
//   RetransRequest (type 2):  a = first missing seq, b = one past the last missing seq (half-open)
// Retransmits are the ORIGINAL packets, so packet boundaries never change after first send.

#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

#include "apex/networking/md_feed.hpp"

namespace apex::networking {

inline constexpr uint32_t kCtlMagic = 0x41505843;  // "APXC"
inline constexpr size_t kCtlSize = 24;
inline constexpr uint64_t kMaxRetransRange = 10000;  // bounds work per request (anti-amplification)

enum class CtlType : uint8_t { Heartbeat = 1, RetransRequest = 2 };
struct CtlMsg {
    CtlType type = CtlType::Heartbeat;
    uint64_t a = 0;
    uint64_t b = 0;
};
enum class CtlDecode { Ok, TooShort, BadMagic, BadLength, BadType, BadRange };

inline void ctl_encode(CtlType t, uint64_t a, uint64_t b, std::vector<uint8_t>& out) {
    out.clear();
    auto put = [&](uint64_t v, int bytes) {
        for (int i = bytes - 1; i >= 0; --i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
    };
    put(kCtlMagic, 4);
    out.push_back(static_cast<uint8_t>(t));
    out.insert(out.end(), 3, 0);
    put(a, 8);
    put(b, 8);
}

inline CtlDecode ctl_decode(const uint8_t* d, size_t n, CtlMsg& m) {
    if (n < kCtlSize) return CtlDecode::TooShort;
    if (n != kCtlSize) return CtlDecode::BadLength;
    auto get = [&](size_t off, int bytes) {
        uint64_t r = 0;
        for (int i = 0; i < bytes; ++i) r = (r << 8) | d[off + static_cast<size_t>(i)];
        return r;
    };
    if (get(0, 4) != kCtlMagic) return CtlDecode::BadMagic;
    const uint8_t t = d[4];
    if (t != 1 && t != 2) return CtlDecode::BadType;
    const uint64_t a = get(8, 8), b = get(16, 8);
    if (t == 2 && (b <= a || b - a > kMaxRetransRange)) return CtlDecode::BadRange;
    m.type = static_cast<CtlType>(t);
    m.a = a;
    m.b = b;
    return CtlDecode::Ok;
}

class Publisher {
public:
    explicit Publisher(size_t history_packets) : cap_(history_packets) {}

    // Assigns the next `count` sequence numbers, stores the packet for retransmit, returns its bytes.
    std::vector<uint8_t> publish(const uint8_t* payload, size_t len, uint16_t count) {
        Entry e{next_, count, {}};
        if (!md_encode(next_, count, payload, len, e.bytes)) return {};
        next_ += count;
        std::vector<uint8_t> out = e.bytes;
        history_.push_back(std::move(e));
        if (history_.size() > cap_) history_.pop_front();
        return out;
    }

    std::vector<uint8_t> heartbeat() const {
        std::vector<uint8_t> b;
        ctl_encode(CtlType::Heartbeat, next_, 0, b);
        return b;
    }

    // Original packets overlapping [begin, end). complete == false if any part was evicted from history.
    std::vector<std::vector<uint8_t>> retransmit(uint64_t begin, uint64_t end, bool& complete) const {
        std::vector<std::vector<uint8_t>> out;
        if (end > next_) end = next_;
        complete = true;
        if (begin >= end) return out;
        if (history_.empty() || history_.front().first > begin) complete = false;
        for (const Entry& e : history_)
            if (e.first + e.count > begin && e.first < end) out.push_back(e.bytes);
        return out;
    }

    uint64_t next_seq() const { return next_; }

private:
    struct Entry {
        uint64_t first;
        uint16_t count;
        std::vector<uint8_t> bytes;
    };
    size_t cap_;
    uint64_t next_ = 1;
    std::deque<Entry> history_;
};

enum class SubKind { Data, Heartbeat, Bad };

struct SubEvent {
    SubKind kind = SubKind::Bad;
    bool deliver = false;  // Data only: messages [skip, pkt.count) of this packet are new to the application
    uint16_t skip = 0;
    MdPacketView pkt{};
};

class Subscriber {
public:
    SubEvent on_datagram(const uint8_t* d, size_t n) {
        SubEvent ev;
        if (n < 4) return ev;
        const uint32_t magic = (uint32_t{d[0]} << 24) | (uint32_t{d[1]} << 16) | (uint32_t{d[2]} << 8) | d[3];
        if (magic == kMdMagic) {
            if (md_decode(d, n, ev.pkt) != MdDecode::Ok) return ev;
            const SeqResult r = gd_.on_packet(ev.pkt.first_seq, ev.pkt.count);
            ev.kind = SubKind::Data;
            switch (r.event) {
                case SeqEvent::Duplicate: break;
                case SeqEvent::Invalid:
                    ev.kind = SubKind::Bad;  // treated like a malformed datagram: not delivered, no retransmit request
                    break;
                case SeqEvent::Invalid:
                    ev.kind = SubKind::Bad;  // treated like a malformed datagram: not delivered, no retransmit request
                    break;
                case SeqEvent::PartialOverlap:
                    ev.deliver = true;
                    ev.skip = static_cast<uint16_t>(r.new_from - ev.pkt.first_seq);
                    break;
                default: ev.deliver = true; break;  // InOrder, Gap, GapFilled
            }
        } else if (magic == kCtlMagic) {
            CtlMsg m;
            if (ctl_decode(d, n, m) == CtlDecode::Ok && m.type == CtlType::Heartbeat) {
                ev.kind = SubKind::Heartbeat;
                if (m.a > known_end_) known_end_ = m.a;
            }
        }
        return ev;
    }

    // Ranges the application has not received: recorded gaps plus any tail the publisher announced.
    std::vector<SeqRange> outstanding() const {
        auto v = gd_.missing();
        if (gd_.next_expected() < known_end_) v.push_back({gd_.next_expected(), known_end_});
        return v;
    }
    bool complete() const { return outstanding().empty(); }
    uint64_t next_expected() const { return gd_.next_expected(); }

private:
    GapDetector gd_;
    uint64_t known_end_ = 1;
};

// Splits [r.begin, r.end) into chunks of at most max_len messages.
inline std::vector<SeqRange> split_range(SeqRange r, uint64_t max_len) {
    std::vector<SeqRange> out;
    for (uint64_t b = r.begin; b < r.end; b += max_len) out.push_back({b, b + max_len < r.end ? b + max_len : r.end});
    return out;
}

}  // namespace apex::networking
