/*
 * Portions of this file are derived from the IRT DAB library.
 * Copyright (C) 2018 IRT GmbH, Fabian Sattler.
 * Licensed under the GNU Lesser General Public License 2.1 or later.
 */

#include "loas_encoder.h"
#include <algorithm>
#include <utility>

namespace {
class BitWriter {
public:
    explicit BitWriter(const size_t capacity) {
        data.reserve(capacity);
    }

    void add_bits(const uint32_t value, size_t count) {
        while (count > 0) {
            if (byte_bits == 0) {
                data.push_back(0);
            }

            const size_t copy_bits = std::min(count, 8 - byte_bits);
            const uint8_t copy_data = static_cast<uint8_t>((value >> (count - copy_bits)) & (0xFF >> (8 - copy_bits)));
            data.back() |= static_cast<uint8_t>(copy_data << (8 - byte_bits - copy_bits));
            byte_bits = (byte_bits + copy_bits) % 8;
            count -= copy_bits;
        }
    }

    void add_bytes(const uint8_t *input, const size_t length) {
        if (length == 0) {
            return;
        }

        if (byte_bits == 0) {
            data.insert(data.end(), input, input + length);
            return;
        }

        const size_t start = data.size();
        data.resize(start + length);
        data[start - 1] |= static_cast<uint8_t>(input[0] >> byte_bits);

        for (size_t index = 0; index + 1 < length; index++) {
            data[start + index] = static_cast<uint8_t>((input[index] << (8 - byte_bits)) | (input[index + 1] >> byte_bits));
        }

        data.back() = static_cast<uint8_t>(input[length - 1] << (8 - byte_bits));
    }

    std::vector<uint8_t> finish() {
        const size_t audio_mux_length = data.size() - 3;
        data[1] |= static_cast<uint8_t>((audio_mux_length >> 8) & 0x1F);
        data[2] = static_cast<uint8_t>(audio_mux_length & 0xFF);
        return std::move(data);
    }

private:
    std::vector<uint8_t> data;
    size_t byte_bits = 0;
};
}

std::vector<uint8_t> LOASEncoder::encode(const std::vector<uint8_t> &access_unit, const uint32_t sampling_rate, const uint8_t channels, const bool sbr) {
    // Header, payload-length bytes and the final partial byte are known here.
    BitWriter writer(access_unit.size() + access_unit.size() / 255 + (sbr ? 11 : 10));

    writer.add_bits(0x2B7, 11);
    writer.add_bits(0, 13);
    writer.add_bits(0, 1);
    writer.add_bits(0, 1);
    writer.add_bits(1, 1);
    writer.add_bits(0, 6);
    writer.add_bits(0, 4);
    writer.add_bits(0, 3);

    const uint8_t output_sample_rate_index = sampling_rate == 48000 ? 3 : 5;
    const uint8_t core_sample_rate_index = sbr ? (sampling_rate == 48000 ? 6 : 8) : output_sample_rate_index;
    const uint8_t channel_configuration = channels == 2 ? 2 : 1;

    if (sbr) {
        writer.add_bits(0b00101, 5);
        writer.add_bits(core_sample_rate_index, 4);
        writer.add_bits(channel_configuration, 4);
        writer.add_bits(output_sample_rate_index, 4);
        writer.add_bits(0b00010, 5);
        writer.add_bits(0b100, 3);
    } else {
        writer.add_bits(0b00010, 5);
        writer.add_bits(core_sample_rate_index, 4);
        writer.add_bits(channel_configuration, 4);
        writer.add_bits(0b100, 3);
    }

    writer.add_bits(0, 3);
    writer.add_bits(0xFF, 8);
    writer.add_bits(0, 1);
    writer.add_bits(0, 1);

    for (size_t index = 0; index < access_unit.size() / 255; index++) {
        writer.add_bits(0xFF, 8);
    }

    writer.add_bits(access_unit.size() % 255, 8);
    writer.add_bytes(access_unit.data(), access_unit.size());
    return writer.finish();
}
