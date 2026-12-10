#pragma once
// Exact integer position / cash / fee / equity / drawdown tracking for strategy simulation.
// Units: prices and cash are in ticks (1 tick = $0.0001), quantities in shares. No floating point.
// equity(mark) = cash - fees + position * mark, so realized and unrealized PnL are both included.
// Simulation assumption: a fill happens at the stated price with no market impact (documented limitation).

#include <cstdint>
#include <cstdlib>

#include "apex/core/order.hpp"

namespace apex::strategies {

class Portfolio {
public:
    Portfolio(std::int64_t fee_ticks_per_share, std::int64_t max_abs_position)
        : fee_per_share_(fee_ticks_per_share), max_abs_position_(max_abs_position) {}

    // True if filling `qty` more shares on `side` would push |position| beyond the limit.
    bool would_breach(Side side, std::uint32_t qty) const {
        const std::int64_t next = position_ + (side == Side::Buy ? 1 : -1) * static_cast<std::int64_t>(qty);
        return std::llabs(next) > max_abs_position_;
    }

    void apply_fill(Side side, std::int64_t price, std::uint32_t qty) {
        const std::int64_t q = static_cast<std::int64_t>(qty);
        if (side == Side::Buy) {
            position_ += q;
            cash_ -= price * q;
        } else {
            position_ -= q;
            cash_ += price * q;
        }
        fees_ += fee_per_share_ * q;
        traded_shares_ += qty;
        ++fills_;
    }

    std::int64_t equity(std::int64_t mark) const { return cash_ - fees_ + position_ * mark; }

    // Records equity at `mark` for peak / drawdown tracking and returns it. Call once per observation.
    std::int64_t mark(std::int64_t mark_price) {
        const std::int64_t e = equity(mark_price);
        if (!started_ || e > peak_equity_) peak_equity_ = e;
        started_ = true;
        const std::int64_t dd = peak_equity_ - e;
        if (dd > max_drawdown_) max_drawdown_ = dd;
        return e;
    }

    std::int64_t position() const { return position_; }
    std::int64_t cash() const { return cash_; }
    std::int64_t fees() const { return fees_; }
    std::int64_t peak_equity() const { return peak_equity_; }
    std::int64_t max_drawdown() const { return max_drawdown_; }
    std::uint64_t traded_shares() const { return traded_shares_; }
    std::uint64_t fills() const { return fills_; }

private:
    std::int64_t fee_per_share_;
    std::int64_t max_abs_position_;
    std::int64_t position_ = 0;
    std::int64_t cash_ = 0;
    std::int64_t fees_ = 0;
    std::int64_t peak_equity_ = 0;
    std::int64_t max_drawdown_ = 0;
    std::uint64_t traded_shares_ = 0;
    std::uint64_t fills_ = 0;
    bool started_ = false;
};

}  // namespace apex::strategies
