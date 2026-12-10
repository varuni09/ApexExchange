#include "apex/persistence/snapshot.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "apex/persistence/command_codec.hpp"
#include "apex/persistence/crc32.hpp"

namespace apex::persistence {
namespace {
bool write_all(int fd, const uint8_t* p, size_t n) {
    while (n > 0) {
        ssize_t w = ::write(fd, p, n);
        if (w < 0) { if (errno == EINTR) continue; return false; }
        p += w; n -= static_cast<size_t>(w);
    }
    return true;
}
}  // namespace

bool write_snapshot(const std::string& path, const Snapshot& snap) {
    std::vector<uint8_t> buf;
    buf.reserve(kSnapHeaderSize + snap.orders.size() * kSnapOrderSize + 4);
    detail::put(buf, kSnapMagic, 4);
    detail::put(buf, kSnapVersion, 2);
    detail::put(buf, 0, 2);
    detail::put(buf, snap.last_seq, 8);
    detail::put(buf, snap.orders.size(), 8);
    for (const Order& o : snap.orders) {
        auto e = encode_new_order(o);
        buf.insert(buf.end(), e.begin(), e.end());
    }
    detail::put(buf, crc32(buf.data(), buf.size()), 4);

    const std::string tmp = path + ".tmp";
    int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return false;
    bool ok = write_all(fd, buf.data(), buf.size()) && ::fdatasync(fd) == 0;
    ::close(fd);
    if (!ok) { ::unlink(tmp.c_str()); return false; }
    if (::rename(tmp.c_str(), path.c_str()) != 0) { ::unlink(tmp.c_str()); return false; }

    std::filesystem::path dir = std::filesystem::path(path).parent_path();
    if (dir.empty()) dir = ".";
    int dfd = ::open(dir.c_str(), O_RDONLY | O_DIRECTORY);
    if (dfd >= 0) { ::fsync(dfd); ::close(dfd); }
    return true;
}

SnapshotStatus read_snapshot(const std::string& path, Snapshot& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return SnapshotStatus::NotFound;
    std::vector<uint8_t> buf((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const size_t size = buf.size();
    if (size < kSnapHeaderSize + 4) return SnapshotStatus::Corrupt;
    const uint8_t* p = buf.data();
    if (detail::get(p, 4) != kSnapMagic || detail::get(p + 4, 2) != kSnapVersion) return SnapshotStatus::Corrupt;
    const uint64_t last_seq = detail::get(p + 8, 8);
    const uint64_t count = detail::get(p + 16, 8);
    if (count > size / kSnapOrderSize) return SnapshotStatus::Corrupt;
    if (size != kSnapHeaderSize + count * kSnapOrderSize + 4) return SnapshotStatus::Corrupt;
    if (detail::get(p + size - 4, 4) != crc32(p, size - 4)) return SnapshotStatus::Corrupt;

    Snapshot s;
    s.last_seq = last_seq;
    s.orders.reserve(count);
    for (uint64_t i = 0; i < count; ++i) {
        const uint8_t* q = p + kSnapHeaderSize + i * kSnapOrderSize;
        const uint8_t side = q[8], type = q[9];
        if (side > 1 || type > 1) return SnapshotStatus::Corrupt;
        s.orders.push_back(Order{detail::get(q, 8), static_cast<Side>(side), static_cast<OrderType>(type),
                                 static_cast<int64_t>(detail::get(q + 10, 8)),
                                 static_cast<uint32_t>(detail::get(q + 18, 4))});
    }
    out = std::move(s);
    return SnapshotStatus::Ok;
}

}  // namespace apex::persistence
