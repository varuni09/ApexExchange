#include "apex/core/order.hpp"

#include <gtest/gtest.h>

#include <sstream>
#include <string>

namespace apex {
namespace {

Order limit(std::uint64_t id, std::int64_t price, std::uint32_t qty) {
    return {id, Side::Buy, OrderType::Limit, price, qty};
}

TEST(OrderValidation, AcceptsNormalLimitOrder) {
    EXPECT_TRUE(is_valid(limit(1, 1'000'000, 100)));
}

TEST(OrderValidation, RejectsZeroId) {
    EXPECT_FALSE(is_valid(limit(0, 1'000'000, 100)));
}

TEST(OrderValidation, RejectsZeroQuantity) {
    EXPECT_FALSE(is_valid(limit(1, 1'000'000, 0)));
}

TEST(OrderValidation, RejectsNonPositiveLimitPrice) {
    EXPECT_FALSE(is_valid(limit(1, 0, 100)));
    EXPECT_FALSE(is_valid(limit(1, -500, 100)));
}

TEST(OrderValidation, MarketOrderMustHaveZeroPrice) {
    EXPECT_TRUE(is_valid({1, Side::Sell, OrderType::Market, 0, 10}));
    EXPECT_FALSE(is_valid({1, Side::Sell, OrderType::Market, 1'000'000, 10}));
}

std::string price_text(std::int64_t price) {
    std::ostringstream out;
    print_price(out, price);
    return out.str();
}

TEST(PricePrinting, UsesFourDecimalPlaces) {
    EXPECT_EQ(price_text(1'003'000), "$100.3000");
    EXPECT_EQ(price_text(5), "$0.0005");
    EXPECT_EQ(price_text(10'000), "$1.0000");
    EXPECT_EQ(price_text(0), "$0.0000");
}

TEST(PricePrinting, HandlesNegativePrices) {
    EXPECT_EQ(price_text(-500), "-$0.0500");
}

}  // namespace
}  // namespace apex
