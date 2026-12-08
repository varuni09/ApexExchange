// Robustness test: feed the parser and frame reader random garbage.
// They must never crash or read out of bounds. Run under AddressSanitizer
// (as CI does) to make "never reads out of bounds" an actual check.
//
// This is a simple seeded random test, not a coverage-guided fuzzer like
// libFuzzer. It is reproducible and fast, and catches the most common bugs.

#include "apex/marketdata/frame_reader.hpp"
#include "apex/marketdata/itch.hpp"

#include <gtest/gtest.h>

#include <random>
#include <sstream>
#include <string>
#include <vector>

namespace apex::itch {
namespace {

TEST(ItchFuzz, ParserSurvivesRandomBytes) {
    std::mt19937_64 rng(2026);
    const std::string types = "SRHYLVWKJhAFECXDUPQBINOZ";
    std::uint64_t accepted = 0;

    for (int i = 0; i < 200'000; ++i) {
        // Bias the first byte toward real types and the length toward real
        // lengths, so we hit the interesting paths, not just "unknown type".
        std::vector<std::uint8_t> bytes(rng() % 64);
        for (auto& b : bytes) {
            b = static_cast<std::uint8_t>(rng());
        }
        if (!bytes.empty() && rng() % 2 == 0) {
            const char type = types[rng() % types.size()];
            bytes[0] = static_cast<std::uint8_t>(type);
            if (const std::size_t len = expected_length(type); len != 0 && rng() % 2 == 0) {
                bytes.resize(len, 0);
            }
        }
        Message m;
        accepted += parse(bytes, m) == ParseError::None ? 1 : 0;
    }
    EXPECT_GT(accepted, 0u);  // the test must reach the decoding code, not only rejections
}

TEST(ItchFuzz, FrameReaderSurvivesRandomStreams) {
    std::mt19937_64 rng(7);
    for (int i = 0; i < 2'000; ++i) {
        std::string data(rng() % 4096, '\0');
        for (auto& c : data) {
            c = static_cast<char>(rng());
        }
        std::istringstream in(data);
        FrameReader reader(in);
        std::span<const std::uint8_t> msg;
        Message m;
        int frames = 0;
        while (reader.next(msg) == FrameReader::Status::Ok && frames < 10'000) {
            static_cast<void>(parse(msg, m));
            ++frames;
        }
        EXPECT_LE(reader.bytes_consumed(), data.size());
    }
}

}  // namespace
}  // namespace apex::itch
