#include "config/features.h"
#include "helper/audio_statistics.h"
#if DAB_ENABLE_AAC
#include "msc_decoder.h"
#endif
#if DAB_ENABLE_MP2
#include "mp2_decoder.h"
#endif
#include <algorithm>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>

namespace {
void require(const bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

#if DAB_ENABLE_AAC
uint8_t multiply(uint8_t left, uint8_t right) {
    uint8_t result = 0;

    while (right != 0) {
        if ((right & 1) != 0) {
            result ^= left;
        }

        const bool high = (left & 0x80) != 0;
        left <<= 1;
        if (high) {
            left ^= 0x1D;
        }
        right >>= 1;
    }

    return result;
}

uint16_t firecode(const std::vector<uint8_t> &data) {
    uint16_t state = static_cast<uint16_t>(data[2] << 8 | data[3]);

    for (const size_t index: {4, 5, 6, 7, 8, 9, 10, 0, 1}) {
        for (int bit = 0; bit < 8; bit++) {
            state = (state & 0x8000) != 0 ? static_cast<uint16_t>((state << 1) ^ 0x782F) : static_cast<uint16_t>(state << 1);
        }
        state ^= data[index];
    }

    return state;
}

std::vector<uint8_t> superframe(const bool invalid_crc = false) {
    std::vector<uint8_t> data(120, 0);
    data[2] = 0x30;
    data[3] = 0x03;
    data[4] = 0x70;

    for (const auto [start, end]: {std::pair{5, 55}, std::pair{55, 110}}) {
        uint16_t crc = 0xFFFF;
        for (int index = start; index < end - 2; index++) {
            crc ^= static_cast<uint16_t>(data[index] << 8);
            for (int bit = 0; bit < 8; bit++) {
                crc = (crc & 0x8000) != 0 ? static_cast<uint16_t>((crc << 1) ^ 0x1021) : static_cast<uint16_t>(crc << 1);
            }
        }
        crc ^= 0xFFFF;
        data[end - 2] = crc >> 8;
        data[end - 1] = static_cast<uint8_t>(crc) ^ static_cast<uint8_t>(invalid_crc);
    }

    bool found = false;
    for (uint32_t code = 1; code <= 65535; code++) {
        data[0] = code >> 8;
        data[1] = static_cast<uint8_t>(code);
        if (firecode(data) == 0) {
            found = true;
            break;
        }
    }
    require(found, "Could not construct AAC firecode");

    std::vector<uint8_t> generator{1};
    uint8_t root = 1;
    for (int index = 0; index < 10; index++) {
        std::vector<uint8_t> next(generator.size() + 1, 0);
        for (size_t offset = 0; offset < generator.size(); offset++) {
            next[offset] ^= generator[offset];
            next[offset + 1] ^= multiply(generator[offset], root);
        }
        generator = next;
        root = multiply(root, 2);
    }

    auto parity = data;
    for (size_t index = 0; index < 110; index++) {
        const uint8_t coefficient = parity[index];
        for (size_t offset = 1; offset <= 10; offset++) {
            parity[index + offset] ^= multiply(generator[offset], coefficient);
        }
    }
    std::copy(parity.begin() + 110, parity.end(), data.begin() + 110);
    return data;
}

void test_aac_statistics() {
    size_t output = 0;
    MSCDecoder decoder([&output](const MSCDecoder::AccessUnit &) {
        output++;
    },
        nullptr);
    decoder.set_bitrate(8);
    auto good = superframe();
    auto corrected = good;
    corrected[20] ^= 0x55;
    auto uncorrectable = good;
    for (size_t index = 20; index < 28; index++) {
        uncorrectable[index] ^= 0x55;
    }
    std::vector<uint8_t> stream;
    for (const auto &frame: {good, corrected, superframe(true), good, uncorrectable}) {
        stream.insert(stream.end(), frame.begin(), frame.end());
    }
    stream.push_back(0);
    for (size_t offset = 0; offset < stream.size(); offset += 13) {
        decoder.process(std::vector(stream.begin() + offset, stream.begin() + std::min(offset + 13, stream.size())));
    }
    const auto statistics = decoder.get_statistics();
    require(statistics.frames_received == 10 && statistics.frames_output == 7 && output == 7, "AAC frame totals incorrect");
    require(statistics.frames_discarded == 3 && statistics.crc_errors == 3, "AAC CRC errors not counted");
    require(statistics.rs_corrected == 1 && statistics.rs_uncorrectable == 1, "AAC RS corrections/errors not counted");
    require(statistics.dropouts == 2 && statistics.sync_losses == 0, "AAC loss episodes incorrect");
    require(statistics.sampling_rate == 32000 && statistics.channels == 2 && statistics.sbr, "AAC format missing");
    require(statistics.rs_available && statistics.crc_available, "AAC checks unavailable");
    decoder.process(std::vector<uint8_t>(30, 0));
    require(decoder.get_statistics().sync_losses == 1, "AAC sync search counts must be per episode");
    decoder.reset();
    const auto reset = decoder.get_statistics();
    require(reset.frames_received == 0 && reset.dropouts == 0 && reset.sampling_rate == 0, "AAC reset retained statistics");
}
#endif

#if DAB_ENABLE_MP2
void test_mp2_statistics() {
    size_t output = 0;
    MP2Decoder decoder([&output](const MP2Decoder::Frame &) {
        output++;
    },
        nullptr);
    decoder.set_bitrate(128);
    std::vector<uint8_t> frame(384, 0);
    frame[0] = 0xFF;
    frame[1] = 0xFC;
    frame[2] = 0x84;
    frame[3] = 0xC0;
    decoder.process(std::vector(frame.begin(), frame.begin() + 100));
    require(decoder.get_statistics().frames_received == 0, "Partial MP2 frame was counted");
    decoder.process(std::vector(frame.begin() + 100, frame.end()));
    decoder.process(frame);
    decoder.process(std::vector<uint8_t>(30, 0));
    auto statistics = decoder.get_statistics();
    require(statistics.frames_received == 2 && statistics.frames_output == 2 && output == 2, "MP2 frame totals incorrect");
    require(statistics.sampling_rate == 48000 && statistics.channels == 1, "MP2 format missing");
    require(statistics.sync_losses == 1 && statistics.dropouts == 1, "MP2 sync loss counted for every byte");
    require(!statistics.rs_available && !statistics.crc_available, "MP2 must not claim CRC or RS verification");
    decoder.process(frame);
    require(decoder.get_statistics().dropouts == 1, "MP2 recovery created another dropout");
    decoder.set_bitrate(128);
    statistics = decoder.get_statistics();
    require(statistics.frames_received == 0 && statistics.sampling_rate == 0 && statistics.dropouts == 0, "MP2 reset retained statistics");
    auto rejected = frame;
    rejected.insert(rejected.end(), 4, 0);
    decoder.process(rejected);
    require(decoder.get_statistics().frames_discarded == 1 && decoder.get_statistics().frames_output == 0, "MP2 invalid successor not counted");
}
#endif

void test_stall() {
    AudioStatistics statistics;
    statistics.check_gap();
    require(statistics.dropouts == 0, "Initial acquisition counted as dropout");
    statistics.record_output();
    std::this_thread::sleep_for(std::chrono::milliseconds(510));
    statistics.check_gap();
    statistics.check_gap();
    statistics.record_interruption();
    require(statistics.dropouts == 1, "A stalled/error episode must count once");
    statistics.record_output();
    statistics.record_discard();
    statistics.record_discard();
    require(statistics.dropouts == 2, "A new error episode was not counted");
}
}

int main() {
    try {
#if DAB_ENABLE_AAC
        test_aac_statistics();
#endif
#if DAB_ENABLE_MP2
        test_mp2_statistics();
#endif
        test_stall();
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
