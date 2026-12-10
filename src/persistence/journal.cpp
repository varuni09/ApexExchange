#include "apex/persistence/journal.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <fstream>
#include <iterator>

#include "apex/persistence/crc32.hpp"

namespace apex::persistence {
namespace {

void put16(uint8_t* p, uint16_t v) { p[0] = v & 0xFF; p[1] = v >> 8; }
void put32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = (v >> (8 * i)) & 0xFF; }
void put64(uint8_t* p, uint64_t v) { for (int i = 0; i < 8; ++i) p[i] = (v >> (8 * i)) & 0xFF; }
uint16_t get16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t get32(const uint8_t* p) { uint32_t v = 0; for (int i = 3; i >= 0; --i) v = (v << 8) | p[i]; return v; }
uint64_t get64(const uint8_t* p) { uint64_t v = 0; for (int i = 7; i >= 0; --i) v = (v << 8) | p[i]; return v; }

bool write_all(int fd, const uint8_t* p, size_t n) {
    while (n > 0) {
        ssize_t w = ::write(fd, p, n);
        if (w < 0) { if (errno == EINTR) continue; return false; }
        p += w; n -= static_cast<size_t>(w);
    }
    return true;
}

// True if every byte in [p, p + n) is zero.
bool all_zero(const uint8_t* p, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        if (p[i] != 0) return false;
    }
    return true;
}

}  // namespace

RecoveryResult read_journal(const std::string& path) {
    RecoveryResult r;
    std::ifstream in(path, std::ios::binary);
    if (!in) { r.status = RecoveryStatus::IoError; return r; }
    std::vector<uint8_t> buf((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const uint64_t size = buf.size();
    r.file_bytes = size;

    if (size < kFileHeaderSize || get32(buf.data()) != kMagic || get16(buf.data() + 4) != kVersion) {
        r.status = RecoveryStatus::BadHeader;
        return r;
    }
    uint64_t pos = kFileHeaderSize;
    uint64_t expected = 1;
    r.valid_bytes = pos;

    for (;;) {
        if (pos == size) { r.status = RecoveryStatus::Clean; return r; }
        if (size - pos < kRecordHeaderSize + kRecordTrailerSize) {
            r.status = RecoveryStatus::TruncatedTail; return r;
        }
        const uint8_t* h = buf.data() + pos;

        // The header checksum is checked first: until it passes, neither len nor seq is trusted.
        // A torn write leaves a PREFIX of the bytes that were being written (or zeros where the data
        // never reached the disk), so a header that is complete but fails its checksum is a torn tail
        // only if everything from here to the end of the file is zero. Anything else is corruption,
        // and the journal fails closed instead of guessing that the rest of the file can be dropped.
        if (crc32(h, kRecordHeaderCoreSize) != get32(h + kRecordHeaderCoreSize)) {
            r.status = all_zero(h, static_cast<size_t>(size - pos)) ? RecoveryStatus::TruncatedTail
                                                                    : RecoveryStatus::CorruptMiddle;
            return r;
        }
        const uint32_t len = get32(h);
        if (len > kMaxPayload) {  // the header is intact but impossible: not something a torn write produces
            r.status = RecoveryStatus::CorruptMiddle;
            return r;
        }
        const uint64_t end = pos + kRecordHeaderSize + len + kRecordTrailerSize;
        if (end > size) { r.status = RecoveryStatus::TruncatedTail; return r; }
        const uint32_t stored = get32(h + kRecordHeaderSize + len);
        const uint32_t actual = crc32(h, kRecordHeaderSize + len);
        if (stored != actual) {
            r.status = (end == size) ? RecoveryStatus::TruncatedTail : RecoveryStatus::CorruptMiddle;
            return r;
        }
        const uint64_t seq = get64(h + 4);
        if (seq != expected) { r.status = RecoveryStatus::SequenceGap; return r; }

        Record rec;
        rec.seq = seq;
        rec.type = get16(h + 12);
        rec.payload.assign(h + kRecordHeaderSize, h + kRecordHeaderSize + len);
        r.records.push_back(std::move(rec));
        pos = end;
        r.valid_bytes = pos;
        ++expected;
    }
}

bool JournalWriter::open(const std::string& path, SyncMode mode) {
    close();
    mode_ = mode;
    error_.clear();

    bool exists = (::access(path.c_str(), F_OK) == 0);
    if (exists) {
        RecoveryResult r = read_journal(path);
        open_status_ = r.status;
        if (r.status == RecoveryStatus::Clean || r.status == RecoveryStatus::TruncatedTail) {
            if (r.status == RecoveryStatus::TruncatedTail &&
                ::truncate(path.c_str(), static_cast<off_t>(r.valid_bytes)) != 0) {
                error_ = std::string("truncate failed: ") + std::strerror(errno);
                return false;
            }
            next_seq_ = r.records.size() + 1;
        } else {
            error_ = "journal damaged (status " + std::to_string(static_cast<int>(r.status)) +
                     ", valid bytes " + std::to_string(r.valid_bytes) + ")";
            return false;
        }
    }

    fd_ = ::open(path.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd_ < 0) { error_ = std::string("open failed: ") + std::strerror(errno); return false; }

    if (!exists) {
        uint8_t hdr[kFileHeaderSize] = {};
        put32(hdr, kMagic);
        put16(hdr + 4, kVersion);
        if (!write_all(fd_, hdr, sizeof hdr)) { error_ = "header write failed"; close(); return false; }
        if (mode_ == SyncMode::Durable && ::fdatasync(fd_) != 0) { error_ = "fdatasync failed"; close(); return false; }
        next_seq_ = 1;
        open_status_ = RecoveryStatus::Clean;
    }
    return true;
}

uint64_t JournalWriter::append(uint16_t type, const uint8_t* payload, size_t len) {
    if (fd_ < 0 || len > kMaxPayload) return 0;
    std::vector<uint8_t> rec(kRecordHeaderSize + len + kRecordTrailerSize);
    put32(rec.data(), static_cast<uint32_t>(len));
    put64(rec.data() + 4, next_seq_);
    put16(rec.data() + 12, type);
    put16(rec.data() + 14, 0);
    put32(rec.data() + kRecordHeaderCoreSize, crc32(rec.data(), kRecordHeaderCoreSize));
    if (len) std::memcpy(rec.data() + kRecordHeaderSize, payload, len);
    put32(rec.data() + kRecordHeaderSize + len, crc32(rec.data(), kRecordHeaderSize + len));

    if (!write_all(fd_, rec.data(), rec.size())) { error_ = "write failed"; return 0; }
    if (mode_ == SyncMode::Durable && ::fdatasync(fd_) != 0) { error_ = "fdatasync failed"; return 0; }
    return next_seq_++;
}

bool JournalWriter::sync() {
    if (fd_ < 0 || ::fdatasync(fd_) != 0) return false;
    ++sync_count_;
    return true;
}

void JournalWriter::close() {
    if (fd_ >= 0) { ::close(fd_); fd_ = -1; }
}

}  // namespace apex::persistence
