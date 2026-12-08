// Reads an ITCH 5.0 file and reports message counts, parse errors, the time
// range covered and decoding throughput.
//
// Usage:
//   apex_itch_stats <file>                     uncompressed file
//   zcat 12302019.NASDAQ_ITCH50.gz | apex_itch_stats -     stream from gzip, no huge temp file
//   apex_itch_stats <file> <max_messages>      stop early (quick test)

#include "apex/marketdata/frame_reader.hpp"
#include "apex/marketdata/itch.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
    using namespace apex::itch;

    if (argc < 2) {
        std::cerr << "usage: apex_itch_stats <file | -> [max_messages]\n";
        return 1;
    }
    const std::string path = argv[1];
    const std::uint64_t max_messages =
        argc > 2 ? std::strtoull(argv[2], nullptr, 10) : UINT64_MAX;

    std::ios::sync_with_stdio(false);
    std::ifstream file;
    std::istream* input = &std::cin;
    if (path != "-") {
        file.open(path, std::ios::binary);
        if (!file) {
            std::cerr << "cannot open " << path << '\n';
            return 1;
        }
        input = &file;
    }

    FrameReader reader(*input);
    std::array<std::uint64_t, 256> type_counts{};
    std::array<std::uint64_t, 5> error_counts{};
    std::uint64_t messages = 0;
    bool have_first_ts = false;
    std::uint64_t first_ts = 0;
    std::uint64_t last_ts = 0;
    std::uint64_t timestamp_decreases = 0;
    std::uint64_t stocks_in_directory = 0;

    const auto start = std::chrono::steady_clock::now();
    std::span<const std::uint8_t> bytes;
    Message message;
    FrameReader::Status status = FrameReader::Status::Ok;

    while (messages < max_messages && (status = reader.next(bytes)) == FrameReader::Status::Ok) {
        ++messages;
        const ParseError error = parse(bytes, message);
        if (error != ParseError::None) {
            ++error_counts[static_cast<std::size_t>(error)];
            continue;
        }
        const auto type = static_cast<unsigned char>(bytes[0]);
        ++type_counts[type];

        const std::uint64_t ts = read_u48(bytes.data() + 5);
        if (!have_first_ts) {
            first_ts = ts;
            have_first_ts = true;
        }
        if (ts < last_ts) {
            ++timestamp_decreases;
        }
        last_ts = ts;
        if (type == 'R') {
            ++stocks_in_directory;
        }
    }
    const double seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();

    std::cout << "File:               " << path << '\n'
              << "Bytes read:         " << reader.bytes_consumed() << '\n'
              << "Messages:           " << messages << '\n'
              << "End state:          "
              << (status == FrameReader::Status::Truncated ? "TRUNCATED (stream ended mid-message)"
                  : messages >= max_messages              ? "stopped at max_messages"
                                                          : "clean end of stream")
              << '\n'
              << "First timestamp:    ";
    print_timestamp(std::cout, first_ts);
    std::cout << "\nLast timestamp:     ";
    print_timestamp(std::cout, last_ts);
    std::cout << "\nTimestamp decreases: " << timestamp_decreases << '\n'
              << "Stocks in directory: " << stocks_in_directory << '\n'
              << "Elapsed:            " << std::fixed << std::setprecision(2) << seconds << " s\n"
              << "Throughput:         " << std::setprecision(0)
              << static_cast<double>(messages) / seconds << " messages/s\n\n";

    std::cout << "Type  Name                             Count\n";
    for (std::size_t t = 0; t < type_counts.size(); ++t) {
        if (type_counts[t] > 0) {
            const char type = static_cast<char>(t);
            std::cout << "  " << type << "   " << std::left << std::setw(30) << message_name(type)
                      << std::right << std::setw(12) << type_counts[t] << '\n';
        }
    }

    std::cout << "\nParse errors:\n";
    bool any_error = false;
    for (std::size_t e = 1; e < error_counts.size(); ++e) {
        if (error_counts[e] > 0) {
            any_error = true;
            std::cout << "  " << to_string(static_cast<ParseError>(e)) << ": " << error_counts[e]
                      << '\n';
        }
    }
    if (!any_error) {
        std::cout << "  none\n";
    }
    return status == FrameReader::Status::Truncated ? 2 : 0;
}
