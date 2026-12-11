// C interface over the real apex::OrderBook, for WebAssembly (Emscripten) and for native tests.
// No matching logic lives here: every order goes through OrderBook::submit / cancel.
// What this file adds: per-session limits, deterministic synthetic order flow, and JSON output.
//
// 64-bit values: ids, prices (ticks) and trade sequence numbers are exchanged as JavaScript numbers (double),
// which are exact up to 2^53 - 1. The wrapper enforces that range, so nothing is silently rounded.
// Every function returns a JSON string owned by the session; it stays valid until the next call on that session.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <map>
#include <memory>
#include <new>
#include <string>
#include <vector>

#include "apex/orderbook/order_book.hpp"

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#define APEX_EXPORT extern "C" EMSCRIPTEN_KEEPALIVE
#else
#define APEX_EXPORT extern "C"
#endif

namespace {

constexpr double kMaxExactInt = 9007199254740991.0;   // 2^53 - 1
constexpr std::int64_t kMinPrice = 1;                  // $0.0001
constexpr std::int64_t kMaxPrice = 1'000'000'000;      // $100,000.0000
constexpr std::uint32_t kMaxQty = 1'000'000;
constexpr std::size_t kMaxRestingOrders = 5000;
constexpr std::size_t kMaxTradeHistory = 10000;
constexpr std::uint32_t kMaxSeedOps = 2'000'000;
constexpr std::int64_t kMid = 1'000'000;               // $100.0000
constexpr std::int64_t kStep = 100;                    // $0.0100 per level

struct SplitMix64 {
    std::uint64_t s;
    explicit SplitMix64(std::uint64_t seed) : s(seed) {}
    std::uint64_t next() {
        std::uint64_t z = (s += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
};

struct Fnv {
    std::uint64_t h = 0xcbf29ce484222325ull;
    void feed(std::uint64_t v) {
        for (int i = 0; i < 8; ++i) {
            h ^= (v >> (8 * i)) & 0xFF;
            h *= 0x100000001b3ull;
        }
    }
};

struct StoredTrade {
    std::uint64_t seq;
    apex::Trade t;
};

struct Session {
    std::unique_ptr<apex::OrderBook> book = std::make_unique<apex::OrderBook>();
    std::deque<StoredTrade> trades;
    std::vector<apex::Trade> scratch;
    std::uint64_t next_order_id = 1;
    std::uint64_t trade_seq = 0;      // number of trades ever executed
    std::uint64_t filled_total = 0;
    std::uint64_t orders_submitted = 0;
    std::uint64_t orders_rejected = 0;
    std::size_t max_resting = kMaxRestingOrders;  // the scenario runner raises this; browser sessions keep the default
    Fnv trade_hash;
    std::string out;

    void reset() {
        book = std::make_unique<apex::OrderBook>();
        trades.clear();
        scratch.clear();
        next_order_id = 1;
        trade_seq = 0;
        filled_total = 0;
        orders_submitted = 0;
        orders_rejected = 0;
        trade_hash = Fnv{};
    }
};

const char* side_name(apex::Side s) { return s == apex::Side::Buy ? "Buy" : "Sell"; }

void put(std::string& o, std::uint64_t v) { o += std::to_string(v); }
void put(std::string& o, std::int64_t v) { o += std::to_string(v); }

const char* error_json(Session* s, const char* msg) {
    s->out = std::string("{\"error\":\"") + msg + "\"}";
    return s->out.c_str();
}

bool valid_int(double v, double lo, double hi) {
    return std::isfinite(v) && v == std::floor(v) && v >= lo && v <= hi;
}

// Validates, submits through the real book, records trades. Returns an error text or nullptr.
// On success fills `sum`, `id` and leaves this order's trades in s.scratch.
const char* do_submit(Session& s, int side, int type, double price, double qty,
                      apex::SubmitSummary& sum, std::uint64_t& id) {
    if (side != 0 && side != 1) return "side must be 0 (buy) or 1 (sell)";
    if (type != 0 && type != 1) return "type must be 0 (limit) or 1 (market)";
    if (!valid_int(qty, 1, kMaxQty)) return "quantity must be a whole number from 1 to 1000000";
    std::int64_t p = 0;
    if (type == 0) {
        if (!valid_int(price, static_cast<double>(kMinPrice), static_cast<double>(kMaxPrice)))
            return "limit price must be a whole number of ticks from 1 to 1000000000";
        p = static_cast<std::int64_t>(price);
        if (s.book->order_count() >= s.max_resting) return "book is full (limit: 5000 resting orders)";
    }
    if (static_cast<double>(s.next_order_id) > kMaxExactInt) return "order id space exhausted";
    id = s.next_order_id++;
    const apex::Order o{id, side == 0 ? apex::Side::Buy : apex::Side::Sell,
                        type == 0 ? apex::OrderType::Limit : apex::OrderType::Market, p,
                        static_cast<std::uint32_t>(qty)};
    s.scratch.clear();
    sum = s.book->submit(o, s.scratch);
    ++s.orders_submitted;
    if (sum.status != apex::SubmitStatus::Accepted) ++s.orders_rejected;
    for (const auto& t : s.scratch) {
        ++s.trade_seq;
        s.filled_total += t.quantity;
        s.trade_hash.feed(t.buy_order_id);
        s.trade_hash.feed(t.sell_order_id);
        s.trade_hash.feed(static_cast<std::uint64_t>(t.price));
        s.trade_hash.feed(t.quantity);
        s.trade_hash.feed(t.aggressor == apex::Side::Buy ? 0 : 1);
        s.trades.push_back({s.trade_seq, t});
        if (s.trades.size() > kMaxTradeHistory) s.trades.pop_front();
    }
    return nullptr;
}

void append_trade(std::string& o, std::uint64_t seq, const apex::Trade& t) {
    o += "{\"seq\":"; put(o, seq);
    o += ",\"buy\":"; put(o, t.buy_order_id);
    o += ",\"sell\":"; put(o, t.sell_order_id);
    o += ",\"price\":"; put(o, t.price);
    o += ",\"qty\":"; put(o, static_cast<std::uint64_t>(t.quantity));
    o += ",\"aggressor\":\""; o += side_name(t.aggressor); o += "\"}";
}

// Deterministic synthetic flow, all of it executed by the real engine.
void run_flow(Session& s, std::uint64_t seed, std::uint32_t n) {
    SplitMix64 rng(seed);
    std::vector<std::uint64_t> issued;
    issued.reserve(n < 100000 ? n : 100000);
    for (std::uint32_t i = 0; i < n; ++i) {
        const std::uint64_t r = rng.next();
        const unsigned kind = static_cast<unsigned>(r % 100);
        const int side = static_cast<int>((r >> 8) & 1);
        const double qty = static_cast<double>(1 + ((r >> 16) % 100));
        const std::int64_t level = 1 + static_cast<std::int64_t>((r >> 32) % 20);  // 1..20 levels from the mid
        apex::SubmitSummary sum;
        std::uint64_t id = 0;
        if (kind < 40) {  // passive limit away from the mid
            const std::int64_t price = side == 0 ? kMid - level * kStep : kMid + level * kStep;
            if (!do_submit(s, side, 0, static_cast<double>(price), qty, sum, id) && issued.size() < 100000) issued.push_back(id);
        } else if (kind < 62) {  // marketable limit: crosses the mid by up to 3 levels
            const std::int64_t cross = 1 + static_cast<std::int64_t>((r >> 40) % 3);
            const std::int64_t price = side == 0 ? kMid + cross * kStep : kMid - cross * kStep;
            if (!do_submit(s, side, 0, static_cast<double>(price), qty, sum, id) && issued.size() < 100000) issued.push_back(id);
        } else if (kind < 78) {  // market order
            do_submit(s, side, 1, 0, qty, sum, id);
        } else if (!issued.empty()) {  // cancel something issued earlier (it may already be gone)
            const std::uint64_t victim = issued[static_cast<std::size_t>((r >> 20) % issued.size())];
            s.book->cancel(victim);
        }
    }
}

std::string hex16(std::uint64_t v) {
    char buf[17];
    std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(v));
    return buf;
}

// Sessions are owned by a registry and addressed by small integer handles. Handles are never reused, so a stale or
// forged handle can only miss: it returns an error document and never touches freed memory.
constexpr std::size_t kMaxSessions = 64;
std::map<int, std::unique_ptr<Session>>& registry() {
    static std::map<int, std::unique_ptr<Session>> r;
    return r;
}
int g_next_handle = 1;
Session* lookup(int h) {
    auto& r = registry();
    const auto it = r.find(h);
    return it == r.end() ? nullptr : it->second.get();
}
constexpr const char* kBadHandle = "{\"error\":\"invalid session handle\"}";

}  // namespace

APEX_EXPORT int apex_create() {
    auto& r = registry();
    if (r.size() >= kMaxSessions || g_next_handle == 0x7fffffff) return 0;
    try {
        const int h = g_next_handle++;
        r.emplace(h, std::make_unique<Session>());
        return h;
    } catch (...) {
        return 0;
    }
}

APEX_EXPORT void apex_destroy(int h) { registry().erase(h); }  // unknown or already destroyed handles are ignored

APEX_EXPORT int apex_session_count() { return static_cast<int>(registry().size()); }

APEX_EXPORT const char* apex_reset(int h) {
    Session* s = lookup(h);
    if (!s) return kBadHandle;
    try {
        s->reset();
        s->out = "{\"ok\":true}";
    } catch (...) {
        return error_json(s, "reset failed");
    }
    return s->out.c_str();
}

// side and type are doubles on purpose: an int parameter would let the WebAssembly boundary silently truncate 0.5 or NaN to 0.
APEX_EXPORT const char* apex_submit(int h, double side_in, double type_in, double price, double qty) {
    Session* s = lookup(h);
    if (!s) return kBadHandle;
    try {
        apex::SubmitSummary sum;
        std::uint64_t id = 0;
        if (!valid_int(side_in, 0, 1)) return error_json(s, "side must be 0 (buy) or 1 (sell)");
        if (!valid_int(type_in, 0, 1)) return error_json(s, "type must be 0 (limit) or 1 (market)");
        const int side = static_cast<int>(side_in), type = static_cast<int>(type_in);
        if (const char* err = do_submit(*s, side, type, price, qty, sum, id)) return error_json(s, err);
        std::string& o = s->out;
        o = "{\"id\":"; put(o, id);
        o += ",\"status\":\""; o += apex::to_string(sum.status).data(); o += "\"";
        o += ",\"filled\":"; put(o, static_cast<std::uint64_t>(sum.filled));
        o += ",\"resting\":"; put(o, static_cast<std::uint64_t>(sum.resting));
        o += ",\"cancelled\":"; put(o, static_cast<std::uint64_t>(sum.cancelled));
        o += ",\"trades\":[";
        const std::size_t n = s->scratch.size();
        for (std::size_t i = 0; i < n; ++i) {
            if (i) o += ",";
            append_trade(o, s->trade_seq - (n - 1 - i), s->scratch[i]);
        }
        o += "]}";
    } catch (...) {
        return error_json(s, "internal error");
    }
    return s->out.c_str();
}

APEX_EXPORT const char* apex_cancel(int h, double id) {
    Session* s = lookup(h);
    if (!s) return kBadHandle;
    if (!valid_int(id, 1, kMaxExactInt)) return error_json(s, "order id must be a whole number >= 1");
    try {
        const bool ok = s->book->cancel(static_cast<std::uint64_t>(id));
        s->out = std::string("{\"id\":") + std::to_string(static_cast<std::uint64_t>(id)) +
                 ",\"cancelled\":" + (ok ? "true" : "false") + "}";
    } catch (...) {
        return error_json(s, "internal error");
    }
    return s->out.c_str();
}

APEX_EXPORT const char* apex_snapshot(int h) {
    Session* s = lookup(h);
    if (!s) return kBadHandle;
    try {
        const auto orders = s->book->snapshot();  // resting orders, best price first, FIFO within a price
        struct Lvl { std::uint64_t qty = 0; std::uint32_t count = 0; };
        std::map<std::int64_t, Lvl, std::greater<>> bids;
        std::map<std::int64_t, Lvl> asks;
        for (const auto& o : orders) {
            auto& l = (o.side == apex::Side::Buy) ? bids[o.price] : asks[o.price];
            l.qty += o.quantity;
            ++l.count;
        }
        std::string& o = s->out;
        o = "{\"bids\":[";
        bool first = true;
        for (const auto& [p, l] : bids) {
            if (!first) o += ",";
            first = false;
            o += "{\"price\":"; put(o, p); o += ",\"qty\":"; put(o, l.qty); o += ",\"orders\":"; put(o, static_cast<std::uint64_t>(l.count)); o += "}";
        }
        o += "],\"asks\":[";
        first = true;
        for (const auto& [p, l] : asks) {
            if (!first) o += ",";
            first = false;
            o += "{\"price\":"; put(o, p); o += ",\"qty\":"; put(o, l.qty); o += ",\"orders\":"; put(o, static_cast<std::uint64_t>(l.count)); o += "}";
        }
        o += "],\"best_bid\":";
        if (auto b = s->book->best_bid()) put(o, *b); else o += "null";
        o += ",\"best_ask\":";
        if (auto a = s->book->best_ask()) put(o, *a); else o += "null";
        o += ",\"spread\":";
        if (auto sp = s->book->spread()) put(o, *sp); else o += "null";
        o += ",\"order_count\":"; put(o, static_cast<std::uint64_t>(s->book->order_count()));
        o += ",\"invariants_ok\":"; o += s->book->check_invariants() ? "true" : "false";
        o += ",\"trade_count\":"; put(o, s->trade_seq);
        o += ",\"filled_total\":"; put(o, s->filled_total);
        o += ",\"orders_submitted\":"; put(o, s->orders_submitted);
        o += ",\"orders\":[";
        first = true;
        for (const auto& r : orders) {
            if (!first) o += ",";
            first = false;
            o += "{\"id\":"; put(o, r.id); o += ",\"side\":\""; o += side_name(r.side);
            o += "\",\"price\":"; put(o, r.price); o += ",\"qty\":"; put(o, static_cast<std::uint64_t>(r.quantity)); o += "}";
        }
        o += "]}";
    } catch (...) {
        return error_json(s, "internal error");
    }
    return s->out.c_str();
}

// Trades with sequence number > after_seq (at most the last 10000 are kept).
APEX_EXPORT const char* apex_trades(int h, double after_seq) {
    Session* s = lookup(h);
    if (!s) return kBadHandle;
    if (!valid_int(after_seq, 0, kMaxExactInt)) return error_json(s, "after_seq must be a whole number >= 0");
    try {
        std::string& o = s->out;
        o = "{\"trades\":[";
        bool first = true;
        for (const auto& st : s->trades) {
            if (static_cast<double>(st.seq) <= after_seq) continue;
            if (!first) o += ",";
            first = false;
            append_trade(o, st.seq, st.t);
        }
        o += "],\"last_seq\":"; put(o, s->trade_seq);
        o += ",\"history_limit\":"; put(o, static_cast<std::uint64_t>(kMaxTradeHistory)); o += "}";
    } catch (...) {
        return error_json(s, "internal error");
    }
    return s->out.c_str();
}

// Adds deterministic synthetic order flow to this session (for the interactive terminal).
APEX_EXPORT const char* apex_seed_market(int h, double seed, double ops) {
    Session* s = lookup(h);
    if (!s) return kBadHandle;
    if (!valid_int(seed, 0, kMaxExactInt)) return error_json(s, "seed must be a whole number >= 0");
    if (!valid_int(ops, 1, 5000)) return error_json(s, "ops must be a whole number from 1 to 5000");
    try {
        run_flow(*s, static_cast<std::uint64_t>(seed), static_cast<std::uint32_t>(ops));
        s->out = std::string("{\"ok\":true,\"resting\":") + std::to_string(s->book->order_count()) + "}";
    } catch (...) {
        return error_json(s, "internal error");
    }
    return s->out.c_str();
}

// Fresh session, `ops` synthetic operations, then a digest over every trade and the final resting orders.
// The same call on a native build and on a WebAssembly build must give the same digest.
static std::string g_scenario_out;
APEX_EXPORT const char* apex_run_scenario(double seed, double ops) {
    if (!valid_int(seed, 0, kMaxExactInt) || !valid_int(ops, 1, kMaxSeedOps)) {
        g_scenario_out = "{\"error\":\"seed must be >= 0 and ops from 1 to 2000000\"}";
        return g_scenario_out.c_str();
    }
    try {
        Session s;
        s.max_resting = 200000;
        run_flow(s, static_cast<std::uint64_t>(seed), static_cast<std::uint32_t>(ops));
        Fnv hh = s.trade_hash;
        for (const auto& o : s.book->snapshot()) {
            hh.feed(o.id);
            hh.feed(o.side == apex::Side::Buy ? 0 : 1);
            hh.feed(static_cast<std::uint64_t>(o.price));
            hh.feed(o.quantity);
        }
        g_scenario_out = "{\"seed\":" + std::to_string(static_cast<std::uint64_t>(seed)) +
                         ",\"ops\":" + std::to_string(static_cast<std::uint64_t>(ops)) +
                         ",\"trades\":" + std::to_string(s.trade_seq) +
                         ",\"filled\":" + std::to_string(s.filled_total) +
                         ",\"resting\":" + std::to_string(s.book->order_count()) +
                         ",\"invariants_ok\":" + (s.book->check_invariants() ? "true" : "false") +
                         ",\"digest\":\"" + hex16(hh.h) + "\"}";
    } catch (...) {
        g_scenario_out = "{\"error\":\"internal error\"}";
    }
    return g_scenario_out.c_str();
}

APEX_EXPORT const char* apex_info() {
    return "{\"abi\":2,\"limits\":{\"max_sessions\":64,\"max_resting_orders\":5000,\"max_quantity\":1000000,\"min_price_ticks\":1,"
           "\"max_price_ticks\":1000000000,\"max_trade_history\":10000,\"ticks_per_dollar\":10000}}";
}
