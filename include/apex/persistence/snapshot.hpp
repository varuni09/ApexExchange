#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "apex/core/order.hpp"

namespace apex::persistence {

inline constexpr uint32_t kSnapMagic = 0x4150534Eu;  // "APSN"
inline constexpr uint16_t kSnapVersion = 1;
inline constexpr size_t kSnapHeaderSize = 24;  // magic 4, version 2, reserved 2, last_seq 8, count 8
inline constexpr size_t kSnapOrderSize = 22;   // same layout as a NewOrder payload

struct Snapshot {
    uint64_t last_seq = 0;       // journal sequence number of the last command included
    std::vector<Order> orders;   // OrderBook::snapshot() order (priority order)
};

enum class SnapshotStatus { Ok, NotFound, Corrupt };

// Atomic: writes <path>.tmp, fdatasync, rename, fsync of the directory.
bool write_snapshot(const std::string& path, const Snapshot& snap);
SnapshotStatus read_snapshot(const std::string& path, Snapshot& out);

}  // namespace apex::persistence
