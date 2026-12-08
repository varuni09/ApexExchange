#pragma once

// Test helper: builds ITCH messages byte by byte, big-endian, exactly as the
// spec lays them out. Used to create known inputs for the parser tests.

#include <cstdint>
#include <string_view>
#include <vector>

namespace apex::testing {

class ItchBuilder {
public:
    ItchBuilder& u8(std::uint8_t v) {
        bytes_.push_back(v);
        return *this;
    }
    ItchBuilder& ch(char c) { return u8(static_cast<std::uint8_t>(c)); }
    ItchBuilder& u16(std::uint16_t v) { return be(v, 2); }
    ItchBuilder& u32(std::uint32_t v) { return be(v, 4); }
    ItchBuilder& u48(std::uint64_t v) { return be(v, 6); }
    ItchBuilder& u64(std::uint64_t v) { return be(v, 8); }

    // Fixed-width alpha field, right-padded with spaces.
    ItchBuilder& alpha(std::string_view text, std::size_t width) {
        for (std::size_t i = 0; i < width; ++i) {
            ch(i < text.size() ? text[i] : ' ');
        }
        return *this;
    }

    // Common 11-byte header.
    ItchBuilder& header(char type, std::uint16_t locate, std::uint16_t tracking, std::uint64_t ts) {
        return ch(type).u16(locate).u16(tracking).u48(ts);
    }

    // Pads with zero bytes up to `size` (for message types whose body we don't decode).
    ItchBuilder& pad_to(std::size_t size) {
        while (bytes_.size() < size) {
            u8(0);
        }
        return *this;
    }

    const std::vector<std::uint8_t>& bytes() const { return bytes_; }

private:
    ItchBuilder& be(std::uint64_t v, int width) {
        for (int i = width - 1; i >= 0; --i) {
            bytes_.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
        }
        return *this;
    }

    std::vector<std::uint8_t> bytes_;
};

// Appends one message to a stream buffer with its 2-byte big-endian length prefix.
inline void append_framed(std::vector<std::uint8_t>& stream, const std::vector<std::uint8_t>& msg) {
    stream.push_back(static_cast<std::uint8_t>(msg.size() >> 8));
    stream.push_back(static_cast<std::uint8_t>(msg.size() & 0xFF));
    stream.insert(stream.end(), msg.begin(), msg.end());
}

}  // namespace apex::testing
