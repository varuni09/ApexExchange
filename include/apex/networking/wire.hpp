#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

#include "apex/persistence/command_codec.hpp"

namespace apex::net {

inline constexpr uint32_t kMaxFrameBody = 1024;

inline constexpr uint8_t kMsgNewOrder = 1;
inline constexpr uint8_t kMsgCancel = 2;
inline constexpr uint8_t kMsgOrderAck = 0x81;    // id 8, status 1, filled 4, resting 4, cancelled 4 (21 bytes)
inline constexpr uint8_t kMsgTrade = 0x82;       // buy id 8, sell id 8, price 8, qty 4, aggressor 1 (29 bytes)
inline constexpr uint8_t kMsgCancelAck = 0x83;   // id 8, found 1 (9 bytes)
inline constexpr uint8_t kMsgReject = 0x84;      // offending type 1, reason 1 (1 = malformed payload, 2 = unknown type)

inline void append_frame(std::vector<uint8_t>& out, uint8_t type, const std::vector<uint8_t>& payload) {
    persistence::detail::put(out, payload.size() + 1, 4);
    out.push_back(type);
    out.insert(out.end(), payload.begin(), payload.end());
}

struct Frame {
    uint8_t type = 0;
    std::vector<uint8_t> payload;
};

enum class DecodeStatus { NeedMore, GotFrame, Error };

// Incremental decoder: feed it whatever recv() returned, then call next() until it says NeedMore.
class FrameDecoder {
public:
    void feed(const uint8_t* p, size_t n) { buf_.insert(buf_.end(), p, p + n); }

    DecodeStatus next(Frame& f) {
        const size_t avail = buf_.size() - pos_;
        if (avail < 4) { compact(); return DecodeStatus::NeedMore; }
        const uint32_t len = static_cast<uint32_t>(persistence::detail::get(buf_.data() + pos_, 4));
        if (len < 1 || len > kMaxFrameBody) return DecodeStatus::Error;
        if (avail < 4u + len) { compact(); return DecodeStatus::NeedMore; }
        const uint8_t* body = buf_.data() + pos_ + 4;
        f.type = body[0];
        f.payload.assign(body + 1, body + len);
        pos_ += 4u + len;
        return DecodeStatus::GotFrame;
    }

private:
    void compact() {
        if (pos_ > 0) {
            buf_.erase(buf_.begin(), buf_.begin() + static_cast<std::ptrdiff_t>(pos_));
            pos_ = 0;
        }
    }
    std::vector<uint8_t> buf_;
    size_t pos_ = 0;
};

}  // namespace apex::net
