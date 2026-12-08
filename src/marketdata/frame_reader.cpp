#include "apex/marketdata/frame_reader.hpp"

#include "apex/marketdata/itch.hpp"

#include <algorithm>
#include <istream>

namespace apex::itch {

namespace {
// Largest possible frame: 2-byte prefix + 65535-byte message.
constexpr std::size_t kMaxFrame = 2 + 0xFFFF;
}  // namespace

FrameReader::FrameReader(std::istream& in, std::size_t buffer_size)
    : in_(in), buffer_(std::max(buffer_size, kMaxFrame)) {}

bool FrameReader::ensure_available(std::size_t count) {
    if (end_ - begin_ >= count) {
        return true;
    }
    // Move the unread tail to the front of the buffer, then refill after it.
    std::copy(buffer_.begin() + static_cast<std::ptrdiff_t>(begin_),
              buffer_.begin() + static_cast<std::ptrdiff_t>(end_), buffer_.begin());
    end_ -= begin_;
    begin_ = 0;

    while (end_ < count) {
        in_.read(reinterpret_cast<char*>(buffer_.data() + end_),
                 static_cast<std::streamsize>(buffer_.size() - end_));
        const auto got = static_cast<std::size_t>(in_.gcount());
        if (got == 0) {
            return false;  // end of stream (or read error)
        }
        end_ += got;
    }
    return true;
}

FrameReader::Status FrameReader::next(std::span<const std::uint8_t>& message) {
    if (!ensure_available(2)) {
        return end_ == begin_ ? Status::EndOfStream : Status::Truncated;
    }
    const std::size_t length = read_u16(buffer_.data() + begin_);

    if (!ensure_available(2 + length)) {
        return Status::Truncated;
    }
    message = std::span<const std::uint8_t>(buffer_.data() + begin_ + 2, length);
    begin_ += 2 + length;
    consumed_ += 2 + length;
    return Status::Ok;
}

}  // namespace apex::itch
