// Usage: apex_exchange_server <port> <journal path>
// If the journal exists, the book is rebuilt from it before serving. Ctrl-C stops the server.
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <vector>

#include "apex/networking/server.hpp"
#include "apex/persistence/recovery.hpp"

namespace {
apex::net::Server* g_server = nullptr;
void on_signal(int) { if (g_server) g_server->stop(); }
}  // namespace

int main(int argc, char** argv) {
    const bool gc = (argc == 4 && std::string(argv[3]) == "--group-commit");
    if (argc != 3 && !gc && !(argc == 5 && std::string(argv[3]) == "--sync-every")) { std::fprintf(stderr, "usage: %s <port> <journal path>\n", argv[0]); return 2; }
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
    apex::net::Server server(book, &journal);
    if (!server.listen_on(port)) { std::fprintf(stderr, "listen failed: %s\n", server.error().c_str()); return 1; }
    if (argc == 5) server.set_sync_every(static_cast<uint32_t>(std::atoi(argv[4])));
    if (gc) server.set_group_commit(true);
    g_server = &server;
    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);
    std::printf("listening on 127.0.0.1:%u\n", server.port());
    std::fflush(stdout);
    server.run();
    std::printf("stopped; %zu resting orders\n", book.order_count());
    return 0;
}
