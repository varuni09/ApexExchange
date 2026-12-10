#pragma once
// Strategy simulation sandbox (Phase 8b).
// A seeded background order flow drives a simulated OrderBook. Strategy orders go into the SAME book, so they have
// market impact inside the simulation. This is not historical replay and says nothing about real-market impact.
// Fills are attributed from the trade stream: any trade side whose order id >= kStrategyIdBase belongs to the strategy
// (resting fills and aggressive fills alike). Fills happen at the book's trade price; fees are per share (Portfolio).
// Deterministic: same SimConfig + same strategy => identical SimResult.

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <random>
#include <vector>

#include "apex/core/order.hpp"
#include "apex/orderbook/order_book.hpp"
#include "apex/strategies/portfolio.hpp"

namespace apex::strategies {

inline constexpr std::uint64_t kStrategyIdBase = 1ull << 40;

struct MarketView {
    std::optional<std::int64_t> best_bid;
    std::optional<std::int64_t> best_ask;
    std::int64_t mid = 0;  // (bid + ask) / 2 when both sides exist, else the last known mid
};

struct Actions {
    std::vector<Order> submits;
    std::vector<std::uint64_t> cancels;
    std::uint64_t next_id = kStrategyIdBase;

    std::uint64_t add(Side side, OrderType type, std::int64_t price, std::uint32_t qty) {
        const std::uint64_t id = next_id++;
        submits.push_back(Order{id, side, type, price, qty});
        return id;
    }
    void clear() {  // next_id persists so ids stay unique for the whole run
        submits.clear();
        cancels.clear();
    }
};

class Strategy {
public:
    virtual ~Strategy() = default;
    virtual void on_step(std::uint64_t step, const MarketView& view, const Portfolio& pf, Actions& out) = 0;
};

class NullStrategy final : public Strategy {
public:
    void on_step(std::uint64_t, const MarketView&, const Portfolio&, Actions&) override {}
};

// Splits `total` shares into `slices` market orders, one every `interval` steps starting at `start_step`.
class TwapStrategy final : public Strategy {
public:
    TwapStrategy(Side side, std::uint32_t total, std::uint64_t start_step, std::uint64_t slices, std::uint64_t interval)
        : side_(side), total_(total), start_(start_step), slices_(slices == 0 ? 1 : slices), interval_(interval == 0 ? 1 : interval) {}

    void on_step(std::uint64_t step, const MarketView& view, const Portfolio& pf, Actions& out) override {
        if (step < start_ || (step - start_) % interval_ != 0) return;
        const std::uint64_t k = (step - start_) / interval_;
        if (k >= slices_) return;
        if (!arrival_) arrival_ = view.mid;
        std::uint32_t qty = static_cast<std::uint32_t>(total_ / slices_);
        if (k == slices_ - 1) qty += static_cast<std::uint32_t>(total_ % slices_);
        if (qty == 0 || pf.would_breach(side_, qty)) return;
        out.add(side_, OrderType::Market, 0, qty);
    }

    std::optional<std::int64_t> arrival_mid() const { return arrival_; }

private:
    Side side_;
    std::uint32_t total_;
    std::uint64_t start_;
    std::uint64_t slices_;
    std::uint64_t interval_;
    std::optional<std::int64_t> arrival_;
};

// Cancels and re-quotes both sides every step around the book mid. Inventory skew moves both quotes against the position.
class MarketMaker final : public Strategy {
public:
    MarketMaker(std::int64_t half_spread, std::int64_t skew_per_share, std::uint32_t qty, std::int64_t tick)
        : half_(half_spread), skew_(skew_per_share), qty_(qty), tick_(tick) {}

    void on_step(std::uint64_t, const MarketView& view, const Portfolio& pf, Actions& out) override {
        for (const std::uint64_t id : live_) out.cancels.push_back(id);
        live_.clear();
        if (view.mid <= 0) return;
        const std::int64_t skew = -pf.position() * skew_;
        const std::int64_t bid = round_down(view.mid - half_ + skew);
        std::int64_t ask = -round_down(-(view.mid + half_ + skew));
        if (bid < tick_) return;
        if (ask <= bid) ask = bid + tick_;
        if (!pf.would_breach(Side::Buy, qty_)) live_.push_back(out.add(Side::Buy, OrderType::Limit, bid, qty_));
        if (!pf.would_breach(Side::Sell, qty_)) live_.push_back(out.add(Side::Sell, OrderType::Limit, ask, qty_));
    }

private:
    std::int64_t round_down(std::int64_t x) const { return x - ((x % tick_) + tick_) % tick_; }

    std::int64_t half_;
    std::int64_t skew_;
    std::uint32_t qty_;
    std::int64_t tick_;
    std::vector<std::uint64_t> live_;
};

struct SimConfig {
    std::uint64_t seed = 1;
    std::uint64_t steps = 100000;
    std::int64_t start_mid = 1'000'000;  // $100.0000 in ticks
    std::int64_t tick = 100;             // price grid step: $0.01
    std::int64_t fee_per_share = 5;      // ticks per share per fill
    std::int64_t max_abs_position = 1000;
};

struct SimResult {
    std::int64_t final_mid = 0;
    std::int64_t final_equity = 0;
    std::int64_t cash = 0;
    std::int64_t fees = 0;
    std::int64_t position = 0;
    std::int64_t max_drawdown = 0;
    std::int64_t notional = 0;  // sum of price * quantity over strategy fills
    std::int64_t max_abs_position_seen = 0;
    std::uint64_t fills = 0;
    std::uint64_t traded_shares = 0;
    std::uint64_t background_orders = 0;
    std::uint64_t book_orders = 0;
    bool invariants_ok = false;
    bool operator==(const SimResult& other) const {
        return final_mid == other.final_mid && final_equity == other.final_equity && cash == other.cash &&
               fees == other.fees && position == other.position && max_drawdown == other.max_drawdown &&
               notional == other.notional && max_abs_position_seen == other.max_abs_position_seen &&
               fills == other.fills && traded_shares == other.traded_shares &&
               background_orders == other.background_orders && book_orders == other.book_orders &&
               invariants_ok == other.invariants_ok;
    }
};

inline SimResult run_simulation(const SimConfig& cfg, Strategy& strat) {
    OrderBook book;
    Portfolio pf(cfg.fee_per_share, cfg.max_abs_position);
    std::mt19937_64 rng(cfg.seed);
    std::vector<Trade> trades;
    Actions actions;
    SimResult res;
    std::uint64_t bg_id = 1;
    std::int64_t center = cfg.start_mid;
    std::int64_t last_mid = cfg.start_mid;

    const auto attribute = [&]() {
        for (const Trade& t : trades) {
            const auto q = static_cast<std::int64_t>(t.quantity);
            if (t.buy_order_id >= kStrategyIdBase) {
                pf.apply_fill(Side::Buy, t.price, t.quantity);
                res.notional += t.price * q;
            }
            if (t.sell_order_id >= kStrategyIdBase) {
                pf.apply_fill(Side::Sell, t.price, t.quantity);
                res.notional += t.price * q;
            }
            res.max_abs_position_seen = std::max<std::int64_t>(res.max_abs_position_seen, std::llabs(pf.position()));
        }
    };
    const auto submit = [&](const Order& o) {
        trades.clear();
        static_cast<void>(book.submit(o, trades));
        attribute();
    };

    for (std::int64_t k = 1; k <= 20; ++k) {  // initial ladder
        submit(Order{bg_id++, Side::Buy, OrderType::Limit, center - k * cfg.tick, 100});
        submit(Order{bg_id++, Side::Sell, OrderType::Limit, center + k * cfg.tick, 100});
    }

    for (std::uint64_t step = 0; step < cfg.steps; ++step) {
        const std::uint64_t r = rng() % 7;
        if (r == 0) center -= cfg.tick;
        else if (r == 1) center += cfg.tick;
        center = std::max<std::int64_t>(center, 50 * cfg.tick);

        for (int i = 0; i < 2; ++i) {  // background flow: 2 orders per step
            const Side side = (rng() & 1) ? Side::Sell : Side::Buy;
            const std::uint64_t kind = rng() % 100;
            if (kind < 15) {
                const auto qty = static_cast<std::uint32_t>(1 + rng() % 50);
                submit(Order{bg_id++, side, OrderType::Market, 0, qty});
            } else {
                const std::int64_t off = static_cast<std::int64_t>(rng() % 14) - 3;  // -3 crosses the mid
                const std::int64_t px = side == Side::Buy ? center - off * cfg.tick : center + off * cfg.tick;
                const auto qty = static_cast<std::uint32_t>(1 + rng() % 100);
                submit(Order{bg_id++, side, OrderType::Limit, std::max<std::int64_t>(px, cfg.tick), qty});
            }
        }

        MarketView view;
        view.best_bid = book.best_bid();
        view.best_ask = book.best_ask();
        if (view.best_bid && view.best_ask) last_mid = (*view.best_bid + *view.best_ask) / 2;
        view.mid = last_mid;

        actions.clear();
        strat.on_step(step, view, pf, actions);
        for (const std::uint64_t id : actions.cancels) static_cast<void>(book.cancel(id));
        for (const Order& o : actions.submits) submit(o);
        pf.mark(last_mid);
    }

    res.final_mid = last_mid;
    res.final_equity = pf.equity(last_mid);
    res.cash = pf.cash();
    res.fees = pf.fees();
    res.position = pf.position();
    res.max_drawdown = pf.max_drawdown();
    res.fills = pf.fills();
    res.traded_shares = pf.traded_shares();
    res.background_orders = bg_id - 1;
    res.book_orders = book.order_count();
    res.invariants_ok = book.check_invariants();
    return res;
}

}  // namespace apex::strategies