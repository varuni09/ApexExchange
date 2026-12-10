#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace apex::persistence {

inline constexpr uint32_t kMagic = 0x41504A4Eu;
inline constexpr uint16_t kVersion = 1;
inline constexpr size_t kFileHeaderSize = 16;
inline constexpr size_t kRecordHeaderSize = 16;
inline constexpr size_t kRecordTrailerSize = 4;
inline constexpr uint32_t kMaxPayload = 1u << 20;

struct Record {
    uint64_t seq = 0;
    uint16_t type = 0;
    std::vector<uint8_t> payload;
};

enum class RecoveryStatus { Clean, TruncatedTail, CorruptMiddle, SequenceGap, BadHeader, IoError };

struct RecoveryResult {
    RecoveryStatus status = RecoveryStatus::IoError;
    std::vector<Record> records;
    uint64_t valid_bytes = 0;  // length of the valid prefix of the file
    uint64_t file_bytes = 0;
};

// Pure read: never modifies the file.
RecoveryResult read_journal(const std::string& path);

enum class SyncMode { None, Buffered, Durable };

class JournalWriter {
public:
    // Opens or creates the journal. Runs recovery; truncates a torn tail; fails on other damage.
    // Returns false and sets error() on failure.
    bool open(const std::string& path, SyncMode mode);
    // Returns the assigned sequence number, or 0 on failure.
    uint64_t append(uint16_t type, const uint8_t* payload, size_t len);
    bool sync();  // fdatasync
    void close();
    uint64_t next_seq() const { return next_seq_; }
    uint64_t sync_count() const { return sync_count_; }
    const std::string& error() const { return error_; }
    RecoveryStatus open_status() const { return open_status_; }
    ~JournalWriter() { close(); }

private:
    int fd_ = -1;
    SyncMode mode_ = SyncMode::Buffered;
    uint64_t next_seq_ = 1;
    uint64_t sync_count_ = 0;
    std::string error_;
    RecoveryStatus open_status_ = RecoveryStatus::Clean;
};

}  // namespace apex::persistence
