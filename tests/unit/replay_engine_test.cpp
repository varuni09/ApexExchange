#include "apex/replay/replay_engine.hpp"

#include <gtest/gtest.h>

namespace apex {
namespace {

itch::Header header(char type, std::uint16_t locate) {
    return {type, locate, 1, 1000};
}

TEST(ReplayEngineTest, ProcessesAddOrder) {
    ReplayEngine engine;

    itch::Symbol symbol{'A','A','P','L',' ',' ',' ',' '};

    engine.process(itch::AddOrder{
        header('A', 1), 100, Side::Buy, 500,
        symbol, 1000000, false, {' ',' ',' ',' '}
    });

    const auto* book = engine.find_book(1);

    ASSERT_NE(book, nullptr);
    EXPECT_EQ(book->order_count(), 1u);
    EXPECT_EQ(book->total_quantity(), 500u);
    EXPECT_EQ(engine.stats().adds, 1u);
}

TEST(ReplayEngineTest, ProcessesExecution) {
    ReplayEngine engine;

    itch::Symbol symbol{'A','A','P','L',' ',' ',' ',' '};

    engine.process(itch::AddOrder{
        header('A', 1), 100, Side::Buy, 500,
        symbol, 1000000, false, {' ',' ',' ',' '}
    });

    engine.process(itch::OrderExecuted{
        header('E', 1), 100, 200, 9001
    });

    const auto* book = engine.find_book(1);

    ASSERT_NE(book, nullptr);
    EXPECT_EQ(book->total_quantity(), 300u);
    EXPECT_EQ(engine.stats().executions, 1u);
}

TEST(ReplayEngineTest, ProcessesCancellation) {
    ReplayEngine engine;

    itch::Symbol symbol{'A','A','P','L',' ',' ',' ',' '};

    engine.process(itch::AddOrder{
        header('A', 1), 100, Side::Buy, 500,
        symbol, 1000000, false, {' ',' ',' ',' '}
    });

    engine.process(itch::OrderCancel{
        header('X', 1), 100, 100
    });

    EXPECT_EQ(engine.find_book(1)->total_quantity(), 400u);
    EXPECT_EQ(engine.stats().cancellations, 1u);
}

TEST(ReplayEngineTest, ProcessesDeletion) {
    ReplayEngine engine;

    itch::Symbol symbol{'A','A','P','L',' ',' ',' ',' '};

    engine.process(itch::AddOrder{
        header('A', 1), 100, Side::Buy, 500,
        symbol, 1000000, false, {' ',' ',' ',' '}
    });

    engine.process(itch::OrderDelete{
        header('D', 1), 100
    });

    EXPECT_EQ(engine.find_book(1)->order_count(), 0u);
    EXPECT_EQ(engine.stats().deletions, 1u);
}

TEST(ReplayEngineTest, ProcessesReplacement) {
    ReplayEngine engine;

    itch::Symbol symbol{'A','A','P','L',' ',' ',' ',' '};

    engine.process(itch::AddOrder{
        header('A', 1), 100, Side::Buy, 500,
        symbol, 1000000, false, {' ',' ',' ',' '}
    });

    engine.process(itch::OrderReplace{
        header('U', 1), 100, 200, 300, 1010000
    });

    const auto* book = engine.find_book(1);

    ASSERT_NE(book, nullptr);
    ASSERT_EQ(book->order_count(), 1u);

    const auto orders = book->snapshot();

    EXPECT_EQ(orders[0].id, 200u);
    EXPECT_EQ(orders[0].quantity, 300u);
    EXPECT_EQ(orders[0].price, 1010000);
    EXPECT_EQ(engine.stats().replacements, 1u);
}

TEST(ReplayEngineTest, MaintainsSeparateStockBooks) {
    ReplayEngine engine;

    itch::Symbol symbol{'A','A','P','L',' ',' ',' ',' '};

    engine.process(itch::AddOrder{
        header('A', 1), 100, Side::Buy, 500,
        symbol, 1000000, false, {' ',' ',' ',' '}
    });

    engine.process(itch::AddOrder{
        header('A', 2), 200, Side::Sell, 300,
        symbol, 1010000, false, {' ',' ',' ',' '}
    });

    EXPECT_EQ(engine.stock_count(), 2u);
    EXPECT_EQ(engine.find_book(1)->total_quantity(), 500u);
    EXPECT_EQ(engine.find_book(2)->total_quantity(), 300u);
}

TEST(ReplayEngineTest, TracksStockDirectory) {
    ReplayEngine engine;

    itch::Symbol symbol{'A','A','P','L',' ',' ',' ',' '};

    engine.process(itch::StockDirectory{
        header('R', 1), symbol, 'Q', 'N', 100, 'N'
    });

    ASSERT_EQ(engine.directory().size(), 1u);
    EXPECT_EQ(itch::trimmed(engine.directory().at(1)), "AAPL");
}

TEST(ReplayEngineTest, IgnoresNonDisplayedTradeReports) {
    ReplayEngine engine;

    itch::Symbol symbol{'A','A','P','L',' ',' ',' ',' '};

    engine.process(itch::NonCrossTrade{
        header('P', 1), 500, 'B', 100,
        symbol, 1000000, 9001
    });

    EXPECT_EQ(engine.stats().ignored, 1u);
    EXPECT_EQ(engine.stock_count(), 0u);
}

TEST(ReplayEngineTest, CountsRejectedEvents) {
    ReplayEngine engine;

    engine.process(itch::OrderDelete{
        header('D', 1), 999
    });

    EXPECT_EQ(engine.stats().rejected, 1u);
}

}  // namespace
}  // namespace apex
