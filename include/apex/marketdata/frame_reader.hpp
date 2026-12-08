#pragma once

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <span>
#include <vector>

namespace apex::itch {

// Splits a stream of length-prefixed messages into individual messages.
//
// File format (Nasdaq ITCH 5.0 sample files): each message is preceded by a
// 2-byte big-endian length, then exactly that many message bytes.
//
//   [len_hi][len_lo][ message bytes ... ][len_hi][len_lo][ message bytes ... ] ...
//
// Reads the stream in large chunks (default 1 MiB) instead of one small read
// per message, because a full trading day contains hundreds of millions of messages.
class FrameReader {
public:
    enum class Status : std::uint8_t {
        Ok,           // `message` holds the next message
        EndOfStream,  // stream ended cleanly between two messages
        Truncated,    // stream ended in the middle of a length prefix or message body
    };

    explicit FrameReader(std::istream& in, std::size_t buffer_size = 1 << 20);

    // On Ok, `message` points into an internal buffer and stays valid ONLY until
    // the next call to next(). Copy anything you need to keep.
    Status next(std::span<const std::uint8_t>& message);

    std::uint64_t bytes_consumed() const { return consumed_; }

private:
    // Makes at least `count` unread bytes available. Returns false if the stream ends first.
    bool ensure_available(std::size_t count);

    std::istream& in_;
    std::vector<std::uint8_t> buffer_;
    std::size_t begin_ = 0;  // first unread byte
    std::size_t end_ = 0;    // one past the last valid byte
    std::uint64_t consumed_ = 0;
};

}  // namespace apex::itch
