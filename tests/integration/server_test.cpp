#include <gtest/gtest.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdio>
#include <thread>

#include "apex/networking/server.hpp"
#include "apex/persistence/command_codec.hpp"

using namespace apex;
using namespace apex::net;
namespace pd = apex::persistence::detail;

namespace {

struct Harness {
    OrderBook book;
    persistence::JournalWriter journal;
    Server server;
    std::thread th;
    explicit Harness(bool use_journal = false) : server(book, use_journal ? &journal : nullptr) {}
    bool start() {
        if (!server.listen_on(0)) return false;
        th = std::thread([this] { server.run(); });
        return true;
    }
    void stop() {
        server.stop();
        if (th.joinable()) th.join();
    }
    ~Harness() { stop(); }
};

int connect_to(uint16_t port) {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    timeval tv{2, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) { ::close(fd); return -1; }
    return fd;
}

bool send_all(int fd, const std::vector<uint8_t>& v) {
    size_t off = 0;
    while (off < v.size()) {
        ssize_t w = ::send(fd, v.data() + off, v.size() - off, MSG_NOSIGNAL);
        if (w <= 0) return false;
        off += static_cast<size_t>(w);
    }
    return true;
}

bool read_exact(int fd, uint8_t* p, size_t n) {
    while (n > 0) {
        ssize_t r = ::read(fd, p, n);
        if (r <= 0) return false;  // EOF, error or 2 s timeout
        p += r;
        n -= static_cast<size_t>(r);
    }
    return true;
}

bool read_frame(int fd, Frame& f) {
    uint8_t h[4];
    if (!read_exact(fd, h, 4)) return false;
    const uint32_t len = static_cast<uint32_t>(pd::get(h, 4));
    if (len < 1 || len > kMaxFrameBody) return false;
    std::vector<uint8_t> body(len);
    if (!read_exact(fd, body.data(), len)) return false;
    f.type = body[0];
    f.payload.assign(body.begin() + 1, body.end());
    return true;
}

std::vector<uint8_t> order_frame(const Order& o) {
    std::vector<uint8_t> f;
    append_frame(f, kMsgNewOrder, persistence::encode_new_order(o));
    return f;
}
std::vector<uint8_t> cancel_frame(uint64_t id) {
    std::vector<uint8_t> f;
    append_frame(f, kMsgCancel, persistence::encode_cancel(id));
    return f;
}

}  // namespace

TEST(Wire, DecoderHandlesSplitAndBatchedFrames) {
    std::vector<uint8_t> bytes;
    append_frame(bytes, 1, {1, 2, 3});
    append_frame(bytes, 2, {});
    FrameDecoder d;
    Frame f;
    d.feed(bytes.data(), 5);
    EXPECT_EQ(d.next(f), DecodeStatus::NeedMore);
    d.feed(bytes.data() + 5, bytes.size() - 5);
    ASSERT_EQ(d.next(f), DecodeStatus::GotFrame);
    EXPECT_EQ(f.type, 1);
    EXPECT_EQ(f.payload.size(), 3u);
    ASSERT_EQ(d.next(f), DecodeStatus::GotFrame);
    EXPECT_EQ(f.type, 2);
    EXPECT_TRUE(f.payload.empty());
    EXPECT_EQ(d.next(f), DecodeStatus::NeedMore);
}

TEST(Wire, DecoderRejectsBadLengths) {
    FrameDecoder d;
    Frame f;
    const uint8_t zero[4] = {0, 0, 0, 0};
    d.feed(zero, 4);
    EXPECT_EQ(d.next(f), DecodeStatus::Error);
    FrameDecoder d2;
    const uint8_t big[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    d2.feed(big, 4);
    EXPECT_EQ(d2.next(f), DecodeStatus::Error);
}

TEST(Server, RestingOrderThenCrossingOrderProducesAcksAndTrade) {
    Harness h;
    ASSERT_TRUE(h.start());
    int fd = connect_to(h.server.port());
    ASSERT_GE(fd, 0);
    Frame f;

    ASSERT_TRUE(send_all(fd, order_frame(Order{1, Side::Buy, OrderType::Limit, 1'000'000, 100})));
    ASSERT_TRUE(read_frame(fd, f));
    ASSERT_EQ(f.type, kMsgOrderAck);
    ASSERT_EQ(f.payload.size(), 21u);
    EXPECT_EQ(pd::get(f.payload.data(), 8), 1u);
    EXPECT_EQ(f.payload[8], static_cast<uint8_t>(SubmitStatus::Accepted));
    EXPECT_EQ(pd::get(f.payload.data() + 9, 4), 0u);    // filled
    EXPECT_EQ(pd::get(f.payload.data() + 13, 4), 100u);  // resting

    ASSERT_TRUE(send_all(fd, order_frame(Order{2, Side::Sell, OrderType::Limit, 1'000'000, 40})));
    ASSERT_TRUE(read_frame(fd, f));
    ASSERT_EQ(f.type, kMsgOrderAck);
    EXPECT_EQ(pd::get(f.payload.data() + 9, 4), 40u);   // filled
    EXPECT_EQ(pd::get(f.payload.data() + 13, 4), 0u);   // resting
    ASSERT_TRUE(read_frame(fd, f));
    ASSERT_EQ(f.type, kMsgTrade);
    ASSERT_EQ(f.payload.size(), 29u);
    EXPECT_EQ(pd::get(f.payload.data(), 8), 1u);        // buy id
    EXPECT_EQ(pd::get(f.payload.data() + 8, 8), 2u);    // sell id
    EXPECT_EQ(pd::get(f.payload.data() + 16, 8), 1'000'000u);
    EXPECT_EQ(pd::get(f.payload.data() + 24, 4), 40u);
    EXPECT_EQ(f.payload[28], static_cast<uint8_t>(Side::Sell));
    ::close(fd);

    h.stop();
    auto snap = h.book.snapshot();
    ASSERT_EQ(snap.size(), 1u);
    EXPECT_EQ(snap[0].id, 1u);
    EXPECT_EQ(snap[0].quantity, 60u);
}

TEST(Server, FrameSentOneByteAtATime) {
    Harness h;
    ASSERT_TRUE(h.start());
    int fd = connect_to(h.server.port());
    ASSERT_GE(fd, 0);
    const auto bytes = order_frame(Order{7, Side::Sell, OrderType::Limit, 1'010'000, 5});
    for (uint8_t b : bytes) ASSERT_TRUE(send_all(fd, {b}));
    Frame f;
    ASSERT_TRUE(read_frame(fd, f));
    EXPECT_EQ(f.type, kMsgOrderAck);
    EXPECT_EQ(pd::get(f.payload.data(), 8), 7u);
    ::close(fd);
}

TEST(Server, MalformedPayloadAndUnknownTypeAreRejectedConnectionSurvives) {
    Harness h;
    ASSERT_TRUE(h.start());
    int fd = connect_to(h.server.port());
    ASSERT_GE(fd, 0);
    Frame f;

    std::vector<uint8_t> bad;
    append_frame(bad, kMsgNewOrder, {1, 2, 3});  // wrong payload size
    ASSERT_TRUE(send_all(fd, bad));
    ASSERT_TRUE(read_frame(fd, f));
    EXPECT_EQ(f.type, kMsgReject);
    EXPECT_EQ(f.payload[1], 1);

    std::vector<uint8_t> unk;
    append_frame(unk, 99, {});
    ASSERT_TRUE(send_all(fd, unk));
    ASSERT_TRUE(read_frame(fd, f));
    EXPECT_EQ(f.type, kMsgReject);
    EXPECT_EQ(f.payload[1], 2);

    ASSERT_TRUE(send_all(fd, order_frame(Order{1, Side::Buy, OrderType::Limit, 1'000'000, 10})));
    ASSERT_TRUE(read_frame(fd, f));
    EXPECT_EQ(f.type, kMsgOrderAck);
    ::close(fd);
}

TEST(Server, InvalidOrderIsAcceptedAsFrameButRejectedByEngine) {
    Harness h;
    ASSERT_TRUE(h.start());
    int fd = connect_to(h.server.port());
    ASSERT_GE(fd, 0);
    Frame f;
    ASSERT_TRUE(send_all(fd, order_frame(Order{1, Side::Buy, OrderType::Limit, 1'000'000, 0})));  // quantity 0
    ASSERT_TRUE(read_frame(fd, f));
    ASSERT_EQ(f.type, kMsgOrderAck);
    EXPECT_EQ(f.payload[8], static_cast<uint8_t>(SubmitStatus::RejectedInvalid));
    ::close(fd);
}

TEST(Server, BadFrameHeaderClosesThatConnectionOnly) {
    Harness h;
    ASSERT_TRUE(h.start());
    int bad = connect_to(h.server.port());
    ASSERT_GE(bad, 0);
    ASSERT_TRUE(send_all(bad, {0xFF, 0xFF, 0xFF, 0xFF}));
    Frame f;
    EXPECT_FALSE(read_frame(bad, f));  // server closed us
    ::close(bad);

    int good = connect_to(h.server.port());
    ASSERT_GE(good, 0);
    ASSERT_TRUE(send_all(good, order_frame(Order{1, Side::Buy, OrderType::Limit, 1'000'000, 10})));
    ASSERT_TRUE(read_frame(good, f));
    EXPECT_EQ(f.type, kMsgOrderAck);
    ::close(good);
}

TEST(Server, TwoClientsShareOneBook) {
    Harness h;
    ASSERT_TRUE(h.start());
    int a = connect_to(h.server.port());
    int b = connect_to(h.server.port());
    ASSERT_GE(a, 0);
    ASSERT_GE(b, 0);
    Frame f;
    ASSERT_TRUE(send_all(a, order_frame(Order{1, Side::Sell, OrderType::Limit, 1'000'000, 10})));
    ASSERT_TRUE(read_frame(a, f));
    ASSERT_TRUE(send_all(b, order_frame(Order{2, Side::Buy, OrderType::Market, 0, 10})));
    ASSERT_TRUE(read_frame(b, f));
    ASSERT_EQ(f.type, kMsgOrderAck);
    EXPECT_EQ(pd::get(f.payload.data() + 9, 4), 10u);  // filled against client A's order
    ::close(a);
    ::close(b);
}

TEST(Server, JournaledSessionRecoversToSameBook) {
    const std::string path = "/tmp/apex_net_" + std::to_string(::getpid()) + ".journal";
    std::remove(path.c_str());
    Harness h(true);
    ASSERT_TRUE(h.journal.open(path, persistence::SyncMode::Buffered));
    ASSERT_TRUE(h.start());
    int fd = connect_to(h.server.port());
    ASSERT_GE(fd, 0);
    Frame f;
    ASSERT_TRUE(send_all(fd, order_frame(Order{1, Side::Buy, OrderType::Limit, 1'000'000, 100})));
    ASSERT_TRUE(read_frame(fd, f));
    ASSERT_TRUE(send_all(fd, order_frame(Order{2, Side::Sell, OrderType::Limit, 1'000'000, 30})));
    ASSERT_TRUE(read_frame(fd, f));  // ack
    ASSERT_TRUE(read_frame(fd, f));  // trade
    ASSERT_TRUE(send_all(fd, order_frame(Order{3, Side::Buy, OrderType::Limit, 990'000, 50})));
    ASSERT_TRUE(read_frame(fd, f));
    ASSERT_TRUE(send_all(fd, cancel_frame(1)));
    ASSERT_TRUE(read_frame(fd, f));
    ASSERT_EQ(f.type, kMsgCancelAck);
    ::close(fd);
    h.stop();
    h.journal.close();

    auto r = persistence::read_journal(path);
    ASSERT_EQ(r.status, persistence::RecoveryStatus::Clean);
    ASSERT_EQ(r.records.size(), 4u);
    OrderBook recovered;
    std::vector<Trade> tr;
    for (const auto& rec : r.records) ASSERT_TRUE(persistence::apply_record(recovered, rec, tr));
    EXPECT_EQ(recovered.snapshot(), h.book.snapshot());
    EXPECT_EQ(tr.size(), 1u);
    std::remove(path.c_str());
}

// ---------------- Group commit ----------------
#include <signal.h>
#include <sys/wait.h>

#include <random>

namespace {

struct GcCmd {
    uint16_t jtype;
    std::vector<uint8_t> payload;
    std::vector<uint8_t> frame;
};

std::vector<GcCmd> gc_commands(uint64_t seed, size_t n) {
    std::mt19937_64 rng(seed);
    std::vector<GcCmd> out;
    uint64_t next_id = 1;
    for (size_t i = 0; i < n; ++i) {
        GcCmd c;
        const unsigned r = static_cast<unsigned>(rng() % 100);
        if (r < 25 && next_id > 1) {
            c.jtype = persistence::kTypeCancel;
            c.payload = persistence::encode_cancel(1 + rng() % (next_id - 1));
        } else {
            Order o{};
            o.id = next_id++;
            o.side = (rng() & 1) ? Side::Buy : Side::Sell;
            o.type = (r < 45) ? OrderType::Market : OrderType::Limit;
            o.price = (o.type == OrderType::Market) ? 0 : 1'000'000 + (static_cast<int64_t>(rng() % 21) - 10) * 100;
            o.quantity = static_cast<uint32_t>(1 + rng() % 100);
            c.jtype = persistence::kTypeNewOrder;
            c.payload = persistence::encode_new_order(o);
        }
        append_frame(c.frame, static_cast<uint8_t>(c.jtype), c.payload);
        out.push_back(std::move(c));
    }
    return out;
}

}  // namespace

TEST(GroupCommit, AckImpliesCommandIsInJournalFileAndFewSyncs) {
    const std::string path = "/tmp/apex_gc_a_" + std::to_string(::getpid()) + ".journal";
    std::remove(path.c_str());
    Harness h(true);
    ASSERT_TRUE(h.journal.open(path, persistence::SyncMode::Buffered));
    h.server.set_group_commit(true);
    ASSERT_TRUE(h.start());
    int fd = connect_to(h.server.port());
    ASSERT_GE(fd, 0);

    std::vector<uint8_t> all;
    for (uint64_t id = 1; id <= 200; ++id) {
        auto f = order_frame(Order{id, Side::Buy, OrderType::Limit, 900'000, 1});
        all.insert(all.end(), f.begin(), f.end());
    }
    ASSERT_TRUE(send_all(fd, all));  // 200 commands in one send

    Frame f;
    for (uint64_t i = 1; i <= 200; ++i) {
        ASSERT_TRUE(read_frame(fd, f));
        ASSERT_EQ(f.type, kMsgOrderAck);
        EXPECT_EQ(pd::get(f.payload.data(), 8), i);
        EXPECT_GE(persistence::read_journal(path).records.size(), i) << "ack " << i << " arrived before its journal record";
    }
    ::close(fd);
    h.stop();
    h.journal.close();
    EXPECT_EQ(persistence::read_journal(path).records.size(), 200u);
    EXPECT_GE(h.journal.sync_count(), 1u);
    EXPECT_LE(h.journal.sync_count(), 20u) << "group commit should need far fewer syncs than commands";
    std::remove(path.c_str());
}

TEST(GroupCommit, KillNineAfterAckNeverLosesAckedCommands) {
    for (int round = 0; round < 15; ++round) {
        const std::string path = "/tmp/apex_gc_k_" + std::to_string(::getpid()) + ".journal";
        std::remove(path.c_str());
        const auto cmds = gc_commands(static_cast<uint64_t>(round) + 1, 3000);
        constexpr size_t W = 20;

        int pfd[2];
        ASSERT_EQ(::pipe(pfd), 0);
        const pid_t pid = ::fork();
        ASSERT_GE(pid, 0);
        if (pid == 0) {
            ::close(pfd[0]);
            OrderBook book;
            persistence::JournalWriter j;
            if (!j.open(path, persistence::SyncMode::Buffered)) _exit(2);
            Server s(book, &j);
            s.set_group_commit(true);
            if (!s.listen_on(0)) _exit(3);
            const uint16_t p = s.port();
            if (::write(pfd[1], &p, sizeof p) != static_cast<ssize_t>(sizeof p)) _exit(4);
            ::close(pfd[1]);
            s.run();
            _exit(0);
        }
        ::close(pfd[1]);
        uint16_t port = 0;
        ASSERT_EQ(::read(pfd[0], &port, sizeof port), static_cast<ssize_t>(sizeof port));
        ::close(pfd[0]);
        const int fd = connect_to(port);
        ASSERT_GE(fd, 0);

        FrameDecoder dec;
        size_t sent = 0, acked = 0;
        auto drain = [&](size_t need) {
            uint8_t buf[4096];
            while (acked < need) {
                const ssize_t r = ::recv(fd, buf, sizeof buf, 0);
                if (r <= 0) return false;
                dec.feed(buf, static_cast<size_t>(r));
                Frame fr;
                while (dec.next(fr) == DecodeStatus::GotFrame)
                    if (fr.type == kMsgOrderAck || fr.type == kMsgCancelAck) ++acked;
            }
            return true;
        };
        auto send_window = [&]() {
            std::vector<uint8_t> w;
            for (size_t k = 0; k < W; ++k) w.insert(w.end(), cmds[sent + k].frame.begin(), cmds[sent + k].frame.end());
            sent += W;
            return send_all(fd, w);
        };

        const size_t windows = 5 + static_cast<size_t>(round) * 8;
        for (size_t w = 0; w < windows; ++w) {
            ASSERT_TRUE(send_window());
            ASSERT_TRUE(drain(sent)) << "round " << round;
        }
        send_window();  // in flight when the process dies; may or may not be acked
        ::kill(pid, SIGKILL);
        int st = 0;
        ::waitpid(pid, &st, 0);
        drain(static_cast<size_t>(-1));  // acks already in the socket buffer still count
        ::close(fd);

        const auto r = persistence::read_journal(path);
        EXPECT_TRUE(r.status == persistence::RecoveryStatus::Clean || r.status == persistence::RecoveryStatus::TruncatedTail)
            << "round " << round << " status " << static_cast<int>(r.status);
        ASSERT_GE(r.records.size(), acked) << "round " << round << ": client was acked for " << acked
                                           << " commands but only " << r.records.size() << " are in the journal";
        EXPECT_GE(acked, windows * W);
        for (size_t i = 0; i < acked; ++i) {
            ASSERT_EQ(r.records[i].type, cmds[i].jtype) << "round " << round << " record " << i;
            ASSERT_EQ(r.records[i].payload, cmds[i].payload) << "round " << round << " record " << i;
        }
        std::remove(path.c_str());
    }
}

// ---------------- Journal pipeline against the real journal ----------------
#include <chrono>
#include <thread>

#include "apex/concurrency/journal_pipeline.hpp"

namespace {
using JPipe = apex::concurrency::JournalPipeline<persistence::JournalWriter, 1024>;
}  // namespace

TEST(JournalPipelineReal, DurableCountNeverExceedsFileAndFinalJournalMatches) {
    const std::string path = "/tmp/apex_jp_a_" + std::to_string(::getpid()) + ".journal";
    std::remove(path.c_str());
    const auto cmds = gc_commands(5, 20000);
    persistence::JournalWriter j;
    ASSERT_TRUE(j.open(path, persistence::SyncMode::Buffered));
    auto pipe = std::make_unique<JPipe>(j);
    pipe->start();
    for (size_t i = 0; i < cmds.size();) {
        const auto r = pipe->submit(cmds[i].jtype, cmds[i].payload.data(), cmds[i].payload.size());
        if (r.status == JPipe::Submit::Full) {
            std::this_thread::yield();
            continue;
        }
        ASSERT_EQ(r.status, JPipe::Submit::Queued);
        ++i;
        if (i % 4000 == 0) {
            const uint64_t d = pipe->durable();  // everything counted durable must already be readable in the file
            EXPECT_GE(persistence::read_journal(path).records.size(), d) << "at command " << i;
        }
    }
    pipe->stop();
    ASSERT_FALSE(pipe->failed());
    EXPECT_EQ(pipe->durable(), cmds.size());
    EXPECT_LE(pipe->syncs(), cmds.size() / 4) << "expected group commit batching";
    pipe.reset();
    j.close();
    const auto r = persistence::read_journal(path);
    EXPECT_EQ(r.status, persistence::RecoveryStatus::Clean);
    ASSERT_EQ(r.records.size(), cmds.size());
    for (size_t i = 0; i < cmds.size(); ++i) {
        ASSERT_EQ(r.records[i].type, cmds[i].jtype) << i;
        ASSERT_EQ(r.records[i].payload, cmds[i].payload) << i;
    }
    std::remove(path.c_str());
}

TEST(JournalPipelineReal, KillNineNeverLosesCommandsReportedDurable) {
    const auto cmds = gc_commands(11, 100000);
    for (int round = 0; round < 10; ++round) {
        const std::string path = "/tmp/apex_jp_k_" + std::to_string(::getpid()) + ".journal";
        std::remove(path.c_str());
        int pfd[2];
        ASSERT_EQ(::pipe(pfd), 0);
        const pid_t pid = ::fork();
        ASSERT_GE(pid, 0);
        if (pid == 0) {
            ::close(pfd[0]);
            persistence::JournalWriter j;
            if (!j.open(path, persistence::SyncMode::Buffered)) _exit(2);
            auto pipe = std::make_unique<JPipe>(j);
            pipe->start();
            uint64_t reported = 0;
            size_t i = 0;
            for (;;) {
                if (i < cmds.size()) {
                    const auto r = pipe->submit(cmds[i].jtype, cmds[i].payload.data(), cmds[i].payload.size());
                    if (r.status == JPipe::Submit::Queued) ++i;
                    else if (r.status == JPipe::Submit::Full) std::this_thread::yield();
                    else _exit(3);
                } else {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
                const uint64_t d = pipe->durable();
                if (d > reported) {
                    reported = d;
                    if (::write(pfd[1], &d, sizeof d) != static_cast<ssize_t>(sizeof d)) _exit(4);
                }
            }
        }
        ::close(pfd[1]);
        const uint64_t target = 300 + static_cast<uint64_t>(round) * 2500;
        uint64_t last = 0, v = 0;
        while (last < target && ::read(pfd[0], &v, sizeof v) == static_cast<ssize_t>(sizeof v)) last = v;
        ASSERT_GE(last, target) << "round " << round << ": child stopped reporting early";
        ::kill(pid, SIGKILL);
        int st = 0;
        ::waitpid(pid, &st, 0);
        while (::read(pfd[0], &v, sizeof v) == static_cast<ssize_t>(sizeof v)) last = v;  // reports already in the pipe
        ::close(pfd[0]);

        const auto r = persistence::read_journal(path);
        EXPECT_TRUE(r.status == persistence::RecoveryStatus::Clean || r.status == persistence::RecoveryStatus::TruncatedTail)
            << "round " << round << " status " << static_cast<int>(r.status);
        ASSERT_GE(r.records.size(), last) << "round " << round << ": child reported " << last << " durable, journal has "
                                          << r.records.size();
        for (size_t i = 0; i < last; ++i) {
            ASSERT_EQ(r.records[i].type, cmds[i].jtype) << "round " << round << " record " << i;
            ASSERT_EQ(r.records[i].payload, cmds[i].payload) << "round " << round << " record " << i;
        }
        std::remove(path.c_str());
    }
}
