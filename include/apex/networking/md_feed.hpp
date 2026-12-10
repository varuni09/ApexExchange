#pragma once
// Market-data feed packet format and sequence/gap tracking (UDP-friendly, no socket code).
// Packet = 16-byte header (big-endian) + payload.
//   u32 magic 'APXM' | u64 first_seq | u16 count | u16 payload_len
// first_seq/count number *messages*; a packet carries `count` messages starting at first_seq.
// Payload is opaque to this layer.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace apex::networking {

inline constexpr uint32_t kMdMagic = 0x4150584D;  // "APXM"
inline constexpr size_t kMdHeaderSize = 16;
inline constexpr size_t kMdMaxPayload = 1400;  // fits one Ethernet MTU datagram

struct MdPacketView {
    uint64_t first_seq = 0;
    uint16_t count = 0;
    const uint8_t* payload = nullptr;
    size_t payload_len = 0;
};

enum class MdDecode { Ok, TooShort, BadMagic, BadLength, BadCount };

inline bool md_encode(uint64_t first_seq, uint16_t count, const uint8_t* payload, size_t len,
                      std::vector<uint8_t>& out) {
    if (count == 0 || len > kMdMaxPayload) return false;
    out.clear();
    out.reserve(kMdHeaderSize + len);
    auto put = [&](uint64_t v, int bytes) {
        for (int i = bytes - 1; i >= 0; --i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
    };
    put(kMdMagic, 4);
    put(first_seq, 8);
    put(count, 2);
    put(len, 2);
    if (len) out.insert(out.end(), payload, payload + len);
    return true;
}

inline MdDecode md_decode(const uint8_t* data, size_t n, MdPacketView& v) {
    if (n < kMdHeaderSize) return MdDecode::TooShort;
    auto get = [&](size_t off, int bytes) {
        uint64_t r = 0;
        for (int i = 0; i < bytes; ++i) r = (r << 8) | data[off + static_cast<size_t>(i)];
        return r;
    };
    if (get(0, 4) != kMdMagic) return MdDecode::BadMagic;
    const uint64_t seq = get(4, 8);
    const uint16_t cnt = static_cast<uint16_t>(get(12, 2));
    const uint16_t len = static_cast<uint16_t>(get(14, 2));
    if (len > kMdMaxPayload || kMdHeaderSize + len != n) return MdDecode::BadLength;
    if (cnt == 0) return MdDecode::BadCount;
    v.first_seq = seq;
    v.count = cnt;
    v.payload = data + kMdHeaderSize;
    v.payload_len = len;
    return MdDecode::Ok;
}

// Half-open range of message sequence numbers [begin, end).
struct SeqRange {
    uint64_t begin;
    uint64_t end;
    bool operator==(const SeqRange&) const = default;
};

enum class SeqEvent {
    InOrder,         // exactly the next expected messages
    Duplicate,       // everything in the packet was already seen
    Gap,             // packet is ahead of expected; a missing range was recorded
    PartialOverlap,  // starts before expected but extends past it; new part accepted
    GapFilled,       // late packet filled (part of) a recorded gap
    Invalid,         // first_seq + count would overflow uint64; packet rejected, state unchanged
    Invalid,         // first_seq + count would overflow uint64; packet rejected, state unchanged
};

struct SeqResult {
    SeqEvent event;
    uint64_t new_from = 0;  // first sequence number in this packet that is new to the receiver
    SeqRange gap{0, 0};     // valid for Gap: the range just found missing
};

class GapDetector {
public:
    explicit GapDetector(uint64_t first_expected = 1) : next_(first_expected) {}

    SeqResult on_packet(uint64_t first_seq, uint16_t count) {
        if (first_seq > UINT64_MAX - count) return {SeqEvent::Invalid, 0, {0, 0}};
        if (first_seq > UINT64_MAX - count) return {SeqEvent::Invalid, 0, {0, 0}};
        const uint64_t end = first_seq + count;
        if (first_seq == next_) {
            next_ = end;
            return {SeqEvent::InOrder, first_seq, {0, 0}};
        }
        if (first_seq > next_) {
            SeqRange g{next_, first_seq};
            missing_.push_back(g);
            next_ = end;
            return {SeqEvent::Gap, first_seq, g};
        }
        // first_seq < next_
        if (end > next_) {
            const uint64_t from = next_;
            next_ = end;
            return {SeqEvent::PartialOverlap, from, {0, 0}};
        }
        // entirely before next_: either fills a recorded gap or is a duplicate
        if (subtract_missing(first_seq, end)) return {SeqEvent::GapFilled, first_seq, {0, 0}};
        return {SeqEvent::Duplicate, end, {0, 0}};
    }

    uint64_t next_expected() const { return next_; }
    const std::vector<SeqRange>& missing() const { return missing_; }

private:
    // Remove [b, e) from the missing ranges; true if anything was removed.
    bool subtract_missing(uint64_t b, uint64_t e) {
        bool changed = false;
        std::vector<SeqRange> out;
        for (const SeqRange& r : missing_) {
            if (e <= r.begin || b >= r.end) {
                out.push_back(r);
                continue;
            }
            changed = true;
            if (r.begin < b) out.push_back({r.begin, b});
            if (e < r.end) out.push_back({e, r.end});
        }
        missing_ = std::move(out);
        return changed;
    }

    uint64_t next_;
    std::vector<SeqRange> missing_;
};

}  // namespace apex::networking
