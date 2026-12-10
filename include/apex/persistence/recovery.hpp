#pragma once
#include <string>
#include <vector>

#include "apex/orderbook/order_book.hpp"
#include "apex/persistence/command_codec.hpp"
#include "apex/persistence/snapshot.hpp"

namespace apex::persistence {

struct RecoverInfo {
    bool used_snapshot = false;
    bool snapshot_corrupt = false;  // a snapshot file existed but failed validation; full replay used
    uint64_t snapshot_seq = 0;
    uint64_t replayed = 0;          // journal records applied after the snapshot
    RecoveryStatus journal_status = RecoveryStatus::IoError;
};

// `book` must be empty. Trades produced by replaying journal records AFTER the snapshot are appended
// to `trades` (trades before the snapshot are not reconstructed). Does not modify any file.
// Returns false if the journal is unusable or inconsistent with the snapshot.
inline bool recover_book(OrderBook& book, const std::string& snapshot_path,
                         const std::string& journal_path, std::vector<Trade>& trades,
                         RecoverInfo& info) {
    info = RecoverInfo{};

    RecoveryResult j = read_journal(journal_path);
    info.journal_status = j.status;
    if (j.status != RecoveryStatus::Clean && j.status != RecoveryStatus::TruncatedTail) return false;

    Snapshot snap;
    SnapshotStatus ss = read_snapshot(snapshot_path, snap);
    if (ss == SnapshotStatus::Corrupt) info.snapshot_corrupt = true;
    if (ss != SnapshotStatus::Ok) snap = Snapshot{};  // fall back to full replay from sequence 1

    if (snap.last_seq > j.records.size()) return false;  // snapshot is ahead of the journal

    std::vector<Trade> scratch;
    for (const Order& o : snap.orders) {
        book.submit(o, scratch);
        if (!scratch.empty()) return false;  // a valid snapshot never crosses
    }
    if (ss == SnapshotStatus::Ok) { info.used_snapshot = true; info.snapshot_seq = snap.last_seq; }

    for (size_t i = static_cast<size_t>(snap.last_seq); i < j.records.size(); ++i) {
        if (!apply_record(book, j.records[i], trades)) return false;
        ++info.replayed;
    }
    return true;
}

}  // namespace apex::persistence
