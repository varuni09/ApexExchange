// Usage: apex_exchange_server <port> <journal path> [--group-commit | --sync-every N | --pipeline [--batch N]]
// If the journal exists, the book is rebuilt from it before serving. Ctrl-C stops the server.
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "apex/networking/server.hpp"
#include "apex/persistence/recovery.hpp"

namespace {
apex::net::Server* g_server = nullptr;
void on_signal(int) { if (g_server) g_server->stop(); }
}  // namespace

int main(int argc, char** argv) {
    const std::string mode = argc >= 4 ? argv[3] : "";
    const bool gc = (mode == "--group-commit" && argc == 4);
    const bool pl = (mode == "--pipeline" && (argc == 4 || (argc == 6 && std::string(argv[4]) == "--batch")));
    const bool se = (mode == "--sync-every" && argc == 5);
    if (argc < 3 || (argc > 3 && !gc && !pl && !se)) {
        std::fprintf(stderr, "usage: %s <port> <journal path> [--group-commit | --sync-every N | --pipeline [--batch N]]\n", argv[0]);
        return 2;
    }
    const auto port = static_cast<uint16_t>(std::atoi(argv[1]));
    const std::string jpath = argv[2];

    apex::OrderBook book;
    if (std::filesystem::exists(jpath)) {
        std::vector<apex::Trade> trades;
        apex::persistence::RecoverInfo info;
        if (!apex::persistence::recover_book(book, "", jpath, trades, info)) {
            std::fprintf(stderr, "recovery failed (journal status %d); refusing to start\n",
                         static_cast<int>(info.journal_status));
            return 1;
        }
        std::printf("recovered %llu journal records, %zu resting orders\n",
                    static_cast<unsigned long long>(info.replayed), book.order_count());
    }
    apex::persistence::JournalWriter journal;
    if (!journal.open(jpath, apex::persistence::SyncMode::Buffered)) {
        std::fprintf(stderr, "journal open failed: %s\n", journal.error().c_str());
        return 1;
    }
    std::unique_ptr<apex::net::JournalPipe> pipe;  // declared after journal: destroyed first
    apex::net::Server server(book, pl ? nullptr : &journal);
    if (!server.listen_on(port)) { std::fprintf(stderr, "listen failed: %s\n", server.error().c_str()); return 1; }
    if (se) server.set_sync_every(static_cast<uint32_t>(std::atoi(argv[4])));
    if (gc) server.set_group_commit(true);
    if (pl) {
        pipe = std::make_unique<apex::net::JournalPipe>(
            journal, argc == 6 ? static_cast<size_t>(std::atoi(argv[5])) : apex::net::JournalPipe::kMaxBatch);
        pipe->start();
        server.set_pipeline(pipe.get());
    }
    g_server = &server;
    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);
    std::printf("listening on 127.0.0.1:%u%s\n", server.port(), pl ? " (pipeline mode)" : "");
    std::fflush(stdout);
    server.run();
    int rc = 0;
    if (!server.error().empty()) { std::fprintf(stderr, "server error: %s\n", server.error().c_str()); rc = 1; }
    if (pipe) {
        pipe->stop();
        std::printf("pipeline: durable=%llu syncs=%llu failed=%d\n",
                    static_cast<unsigned long long>(pipe->durable()),
                    static_cast<unsigned long long>(pipe->syncs()), pipe->failed() ? 1 : 0);
        if (pipe->failed()) rc = 1;
    }
    std::printf("stopped; %zu resting orders\n", book.order_count());
    return rc;
}
