#include "apex/marketdata/frame_reader.hpp"
#include "apex/marketdata/itch.hpp"
#include "apex/replay/replay_engine.hpp"

#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
    using namespace apex;
    using namespace apex::itch;

    if (argc < 2) {
        std::cerr
            << "Usage: apex_market_replay <file | -> [max_messages]\n";
        return 1;
    }

    const std::string path = argv[1];

    const std::uint64_t max_messages =
        argc > 2
            ? std::strtoull(argv[2], nullptr, 10)
            : UINT64_MAX;

    std::ios::sync_with_stdio(false);

    std::ifstream file;
    std::istream* input = &std::cin;

    if (path != "-") {
        file.open(path, std::ios::binary);

        if (!file) {
            std::cerr << "Cannot open " << path << '\n';
            return 1;
        }

        input = &file;
    }

    FrameReader reader(*input);
    ReplayEngine engine;

    std::uint64_t frames = 0;
    std::uint64_t parse_errors = 0;

    std::span<const std::uint8_t> bytes;
    Message message;

    FrameReader::Status status = FrameReader::Status::Ok;

    while (frames < max_messages &&
           (status = reader.next(bytes)) == FrameReader::Status::Ok) {

        ++frames;

        const ParseError error = parse(bytes, message);

        if (error != ParseError::None) {
            ++parse_errors;
            continue;
        }

        engine.process(message);
    }

    const ReplayStats& stats = engine.stats();

    std::cout << "\n========== APEX MARKET REPLAY ==========\n";

    std::cout << "Frames read:          " << frames << '\n';
    std::cout << "Messages processed:   " << stats.messages << '\n';
    std::cout << "Parse errors:         " << parse_errors << '\n';

    std::cout << "\n---------- Replay events ----------\n";

    std::cout << "Add orders:           " << stats.adds << '\n';
    std::cout << "Executions:           " << stats.executions << '\n';
    std::cout << "Cancellations:        " << stats.cancellations << '\n';
    std::cout << "Deletions:            " << stats.deletions << '\n';
    std::cout << "Replacements:         " << stats.replacements << '\n';
    std::cout << "Ignored messages:     " << stats.ignored << '\n';
    std::cout << "Rejected events:      " << stats.rejected << '\n';

    std::cout << "\n---------- Final state ----------\n";

    std::cout << "Stocks in directory:  "
              << engine.directory().size() << '\n';

    std::cout << "Stocks with books:    "
              << engine.stock_count() << '\n';

    std::cout << "Bytes consumed:       "
              << reader.bytes_consumed() << '\n';

    std::cout << "\n---------- Stream status ----------\n";

    if (status == FrameReader::Status::EndOfStream) {
        std::cout << "Clean end of stream\n";
    } else if (status == FrameReader::Status::Truncated) {
        std::cout << "ERROR: Truncated stream\n";
    } else {
        std::cout << "Stopped at message limit\n";
    }

    const bool failed =
        parse_errors != 0 ||
        status == FrameReader::Status::Truncated ||
        stats.rejected != 0;

    std::cout << "========================================\n";

    return failed ? 2 : 0;
}
