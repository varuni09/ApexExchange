#include "apex/analytics/snapshot_csv.hpp"

#include <gtest/gtest.h>

#include <sstream>
#include <string>

namespace apex {
namespace {

TEST(SnapshotCsvTest, WritesHeaderWithRequestedDepth) {
    std::ostringstream out;

    write_snapshot_csv_header(out, 2);

    EXPECT_EQ(
        out.str(),
        "timestamp_ns,symbol,best_bid_price_1e4,"
        "best_ask_price_1e4,spread_price_1e4,midpoint_price_1e4,"
        "bid_quantity,ask_quantity,"
        "bid_1_price_1e4,bid_1_quantity,ask_1_price_1e4,ask_1_quantity,"
        "bid_2_price_1e4,bid_2_quantity,ask_2_price_1e4,ask_2_quantity\n"
    );
}

TEST(SnapshotCsvTest, WritesSnapshotRow) {
    ReplayOrderBook book;
    ASSERT_TRUE(book.add(1, Side::Buy, 10, 10000));
    ASSERT_TRUE(book.add(2, Side::Sell, 15, 10200));

    const auto snapshot = capture_snapshot(book);
    std::ostringstream out;

    write_snapshot_csv_row(out, 123456789, "AAPL", snapshot, 1);

    EXPECT_EQ(
        out.str(),
        "123456789,AAPL,10000,10200,200,10100,10,15,"
        "10000,10,10200,15\n"
    );
}

TEST(SnapshotCsvTest, EscapesSymbolsContainingCommasAndQuotes) {
    MarketSnapshot snapshot;
    std::ostringstream out;

    write_snapshot_csv_row(out, 1, "AB,\"C", snapshot, 0);

    EXPECT_EQ(out.str(), "1,\"AB,\"\"C\",,,,,0,0\n");
}

TEST(SnapshotCsvTest, WritesEmptyLevelsAsEmptyFields) {
    MarketSnapshot snapshot;
    std::ostringstream out;

    write_snapshot_csv_row(out, 1, "TEST", snapshot, 1);

    EXPECT_EQ(out.str(), "1,TEST,,,,,0,0,,,,\n");
}

}  // namespace
}  // namespace apex
