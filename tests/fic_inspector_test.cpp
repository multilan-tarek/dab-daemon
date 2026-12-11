#include "fic_decoder.h"
#include <algorithm>
#include <atomic>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
void require(const bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void checksum(std::vector<uint8_t> &fib) {
    uint16_t crc = 0xFFFF;

    for (size_t index = 0; index < 30; index++) {
        crc ^= static_cast<uint16_t>(fib[index]) << 8;

        for (size_t bit = 0; bit < 8; bit++) {
            crc = (crc & 0x8000) != 0 ? static_cast<uint16_t>(crc << 1 ^ 0x1021) : static_cast<uint16_t>(crc << 1);
        }
    }

    crc = static_cast<uint16_t>(~crc);
    fib[30] = static_cast<uint8_t>(crc >> 8);
    fib[31] = static_cast<uint8_t>(crc);
}

std::vector<uint8_t> fib(const std::vector<uint8_t> &figures) {
    require(figures.size() <= 30, "Test data exceeds FIB capacity");
    std::vector<uint8_t> result(32, 0xFF);
    std::ranges::copy(figures, result.begin());
    checksum(result);
    return result;
}

std::string field(const FICDecoder::Figure &figure, const std::string &name) {
    const auto entry = std::ranges::find_if(figure.fields, [&name](const auto &value) {
        return value.first == name;
    });
    require(entry != figure.fields.end(), "Expected decoded field was missing");
    return entry->second;
}

void test_decoded_fields_raw_data_and_repetition() {
    FICDecoder decoder(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    const auto data = fib({5, 0, 0x10, 0xBC, 0, 0, 5, 1, 40, 0, 0x84, 96});
    decoder.process(data);
    auto history = decoder.get_figures(0, 512);
    require(history.figures.size() == 2, "Multiple FIGs in one FIB were not recorded separately");
    require(history.oldest == 1 && history.revision == 2, "Initial cursor metadata is incorrect");
    const auto &ensemble = history.figures[0];
    require(ensemble.type == 0 && ensemble.extension == 0 && ensemble.status == "Decoded", "FIG identity or status is incorrect");
    require(ensemble.data == std::vector<uint8_t>({5, 0, 0x10, 0xBC, 0, 0}), "FIG header/raw bytes were not preserved");
    require(ensemble.received > 0 && field(ensemble, "Ensemble ID") == "0x10BC", "Timestamp or ensemble fields were lost");
    require(field(history.figures[1], "SubCh[10].Bitrate kbit/s") == "96", "Subchannel parser fields are incorrect");
    decoder.process(data);
    history = decoder.get_figures(2, 512);
    require(history.figures.size() == 2 && history.figures[0].sequence == 3, "Repeated on-air FIGs were suppressed or cursors repeated");
}

void test_invalid_and_unknown_data() {
    FICDecoder decoder(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    auto bad_crc = fib({5, 0, 0x10, 0xBC, 0, 0});
    bad_crc[31] ^= 1;
    decoder.process(bad_crc);
    decoder.process(fib({0x1F, 0}));
    decoder.process(fib({2, 0, 0}));
    decoder.process(fib({0x63, 0xDE, 0xAD, 0xBE}));
    decoder.process(fib({2, 31, 0x42}));
    decoder.process({1, 2, 3});
    decoder.process(fib({0}));
    const auto history = decoder.get_figures(0, 512);
    require(history.figures.size() == 7, "Invalid or unknown input was dropped");
    const auto &figures = history.figures;
    require(figures[0].type == 0xFF && figures[0].status == "CRC error" && figures[0].data == bad_crc, "A bad FIB was decoded or its raw data lost");
    require(field(figures[0], "Received CRC") != field(figures[0], "Calculated CRC"), "CRC error detail is incorrect");
    require(figures[1].status == "Malformed" && figures[1].data.size() == 30, "Oversized FIG was not bounded to its FIB");
    require(figures[2].status == "Malformed", "Truncated decoded payload was accepted");
    require(figures[3].type == 3 && figures[3].extension == -1 && figures[3].status == "Unsupported", "Unknown FIG was misidentified");
    require(figures[4].extension == 31 && figures[4].data == std::vector<uint8_t>({2, 31, 0x42}), "Unknown extension lost its exact raw bytes");
    require(figures[5].status == "Incomplete" && figures[5].data.size() == 3, "Partial FIB was not identified");
    require(figures[6].status == "Malformed" && field(figures[6], "Length") == "0", "Empty FIG was not identified");
    require(decoder.get_statistics().fibs_crc_errors == 1, "Inspector changed CRC statistics");
}

void test_bounds_pagination_and_reset() {
    FICDecoder decoder(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    const auto data = fib({2, 31, 0x42});
    for (size_t index = 0; index < 2200; index++) {
        decoder.process(data);
    }
    const auto metadata = decoder.get_figures(0, 0);
    require(metadata.figures.empty() && metadata.oldest == 153 && metadata.revision == 2200, "History exceeded its 2048-entry bound");
    auto history = decoder.get_figures(0, 65535);
    require(history.figures.size() == 512 && history.figures.front().sequence == metadata.oldest, "Page limit was not clamped");
    uint64_t cursor = 0;
    size_t count = 0;
    do {
        history = decoder.get_figures(cursor, 113);
        count += history.figures.size();
        if (!history.figures.empty()) {
            require(history.figures.front().sequence > cursor, "Pagination repeated a FIG");
            cursor = history.figures.back().sequence;
        }
    } while (!history.figures.empty());
    require(count == 2048 && cursor == 2200, "Pagination skipped retained FIGs");
    decoder.reset();
    history = decoder.get_figures(cursor, 512);
    require(history.generation == metadata.generation + 1 && history.figures.empty() && history.revision > cursor, "Reset did not invalidate the previous generation");
    decoder.process(data);
    history = decoder.get_figures(cursor, 512);
    require(history.figures.size() == 1 && history.figures.front().sequence > cursor, "Sequence numbers repeated after retuning");
}

void test_configuration_replay_is_not_received_twice() {
    FICDecoder decoder(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    decoder.process(fib({3, 7, 4, 1}));
    decoder.process(fib({5, 0x81, 40, 0, 0x84, 96}));
    decoder.process(fib({3, 7, 4, 2}));
    const auto history = decoder.get_figures(0, 512);
    require(history.figures.size() == 3, "Applying cached configuration produced duplicate received FIGs");
    require(history.figures[1].flags == 0x80 && history.figures[1].status == "Next configuration", "C/N FIG was not identified");
    require(field(history.figures[2], "Reconfiguration counter") == "2", "Configuration counter was lost");
    require(std::ranges::none_of(history.figures[2].fields, [](const auto &entry) {
        return entry.first.starts_with("SubCh[");
    }),
        "Cached subchannel fields contaminated the received configuration FIG");
}

void test_following_fields() {
    FICDecoder decoder(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
#if DAB_ENABLE_SERVICE_LINKING
    decoder.process(fib({8, 6, 0xE0, 1, 2, 0xD2, 0x10, 0xD2, 0x11}));
    auto history = decoder.get_figures(0, 512);
    require(field(history.figures.back(), "Linkage[0x001].Identifier[1].ID") == "0xD211", "Linked service fields were lost");
#endif
#if DAB_ENABLE_FREQUENCY_INFO
    decoder.process(fib({9, 21, 0, 6, 0x10, 0xBC, 3, 0, 0x2B, 0x8B}));
    const auto frequencies = decoder.get_figures(0, 512);
    require(field(frequencies.figures.back(), "Frequency[0:0x10BC:0].Entry[0].Frequency kHz") == "178352", "Alternative frequency fields were lost");
#endif
}

void test_snapshot_during_reception() {
    FICDecoder decoder(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    std::atomic<bool> done = false;
    std::thread writer([&decoder, &done] {
        const auto data = fib({2, 31, 0x42});
        for (size_t index = 0; index < 6000; index++) {
            if (index % 1000 == 0) {
                decoder.reset();
            }
            decoder.process(data);
        }
        done = true;
    });
    bool valid = true;
    do {
        const auto history = decoder.get_figures(0, 512);
        uint64_t previous = history.oldest - 1;
        for (const auto &figure: history.figures) {
            valid &= figure.sequence > previous && figure.sequence <= history.revision && figure.data.size() == 3;
            previous = figure.sequence;
        }
    } while (!done);
    writer.join();
    require(valid, "Concurrent snapshot mixed generations or observed a partial FIG");
}
}

int main() {
    try {
        test_decoded_fields_raw_data_and_repetition();
        test_invalid_and_unknown_data();
        test_bounds_pagination_and_reset();
        test_configuration_replay_is_not_received_twice();
        test_following_fields();
        test_snapshot_during_reception();
        std::cout << "FIC inspector capture, CRC, bounds, pagination and concurrent reset passed.\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
