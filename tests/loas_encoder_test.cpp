#include "../src/encoder/loas_encoder.h"

#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <iostream>
#include <limits>
#include <new>
#include <sched.h>
#include <stdexcept>
#include <string_view>
#include <sys/resource.h>
#include <unistd.h>

std::vector<uint8_t> reference_loas_encode(const std::vector<uint8_t> &access_unit, uint32_t sampling_rate, uint8_t channels, bool sbr);

#if defined(LOAS_COUNT_ALLOCATIONS)
static bool count_allocations = false;
static size_t allocation_count = 0;

void *operator new(const size_t size) {
    if (count_allocations) {
        allocation_count++;
    }

    if (void *memory = std::malloc(size ? size : 1)) {
        return memory;
    }

    throw std::bad_alloc();
}

void operator delete(void *memory) noexcept {
    std::free(memory);
}

void operator delete(void *memory, size_t) noexcept {
    std::free(memory);
}
#endif

namespace {
using Encode = std::vector<uint8_t> (*)(const std::vector<uint8_t> &, uint32_t, uint8_t, bool);
uint32_t random_state = 0x7e95761f;
size_t cases = 0;
size_t payload_bytes = 0;
uint64_t output_checksum = 14695981039346656037ULL;

uint32_t next_random() {
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    random_state ^= random_state << 5;
    return random_state;
}

void require(const bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void compare(const std::vector<uint8_t> &input, const uint32_t rate, const uint8_t channels, const bool sbr) {
    const auto saved = input;
    const auto reference = reference_loas_encode(input, rate, channels, sbr);
    const auto actual = LOASEncoder::encode(input, rate, channels, sbr);
    require(actual == reference, "LOAS packet differs from the original encoder");
    require(input == saved, "LOAS encoding modified its input");
    require(actual.size() == input.size() + input.size() / 255 + (sbr ? 11 : 10), "Unexpected packet length");
    const size_t mux_length = (static_cast<size_t>(actual[1] & 0x1F) << 8) | actual[2];
    require(mux_length == ((actual.size() - 3) & 0x1FFF), "LOAS length field or overflow behavior changed");
    require((actual.back() & (sbr ? 3 : 7)) == 0, "Nonzero final padding bits");

    for (const auto byte: actual) {
        output_checksum = (output_checksum ^ byte) * 1099511628211ULL;
    }

    cases++;
    payload_bytes += input.size();
}

void quality() {
    const std::array<size_t, 35> lengths{0, 1, 2, 3, 7, 8, 15, 16, 31, 32, 63, 64, 127, 128, 253, 254, 255, 256, 257, 509, 510, 511, 512, 1023, 1024, 2047, 2048, 4095, 4096, 8190, 8191, 8192, 8193, 16383, 16384};
    const std::array<uint32_t, 6> rates{0, 32000, 44100, 48000, 96000, std::numeric_limits<uint32_t>::max()};
    const std::array<uint8_t, 5> channel_counts{0, 1, 2, 3, 255};

    for (const auto length: lengths) {
        for (unsigned pattern = 0; pattern < 4; pattern++) {
            std::vector<uint8_t> input(length);

            for (size_t index = 0; index < length; index++) {
                input[index] = pattern == 0 ? 0 : pattern == 1 ? 255
                    : pattern == 2                             ? static_cast<uint8_t>(index)
                                                               : static_cast<uint8_t>(next_random());
            }

            for (const auto rate: rates) {
                for (const auto channels: channel_counts) {
                    compare(input, rate, channels, false);
                    compare(input, rate, channels, true);
                }
            }
        }
    }

    for (unsigned byte = 0; byte < 256; byte++) {
        const std::vector<uint8_t> input{static_cast<uint8_t>(byte)};
        compare(input, 48000, 1, false);
        compare(input, 48000, 2, false);
        compare(input, 32000, 1, true);
        compare(input, 48000, 2, true);
    }

    for (unsigned index = 0; index < 512; index++) {
        const size_t length = next_random() % 16385;
        std::vector<uint8_t> input(length);

        for (auto &byte: input) {
            byte = static_cast<uint8_t>(next_random());
        }

        const auto rate = rates[next_random() % rates.size()];
        const auto channels = channel_counts[next_random() % channel_counts.size()];
        compare(input, rate, channels, (next_random() & 1) != 0);
    }

    std::printf("LOAS_EXACT cases=%zu payload_bytes=%zu checksum=%016llx\n", cases, payload_bytes, static_cast<unsigned long long>(output_checksum));
}

void recording(const char *path) {
    std::ifstream file(path, std::ios::binary);
    require(file.is_open(), "Could not open captured LOAS recording");
    const std::vector<uint8_t> data{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    size_t position = 0;
    unsigned frames = 0;

    while (position < data.size()) {
        require(data.size() - position >= 3, "Incomplete captured LOAS header");
        const size_t length = ((static_cast<size_t>(data[position + 1] & 31) << 8) | data[position + 2]) + 3;
        require(length <= data.size() - position, "Incomplete captured LOAS packet");
        const std::vector<uint8_t> packet(data.begin() + position, data.begin() + position + length);
        size_t bit = 0;
        const auto read_bits = [&](const unsigned count) {
            require(bit + count <= packet.size() * 8, "Captured LATM field exceeds packet");
            uint32_t value = 0;

            for (unsigned index = 0; index < count; index++, bit++) {
                value = (value << 1) | ((packet[bit / 8] >> (7 - bit % 8)) & 1);
            }

            return value;
        };
        require(read_bits(11) == 0x2B7, "Unexpected captured LOAS sync");
        require(read_bits(13) == length - 3, "Captured LOAS length mismatch");
        require(read_bits(1) == 0 && read_bits(1) == 0 && read_bits(1) == 1, "Unexpected captured mux configuration");
        require(read_bits(6) == 0 && read_bits(4) == 0 && read_bits(3) == 0, "Unexpected captured LATM layout");
        const auto object = read_bits(5);
        require(object == 2 || object == 5, "Unexpected captured AAC object type");
        const bool sbr = object == 5;
        const auto core_rate = read_bits(4);
        const auto channels = read_bits(4);
        const auto output_rate = sbr ? read_bits(4) : core_rate;
        require(output_rate == 3 || output_rate == 5, "Unexpected captured sample rate");
        require(channels == 1 || channels == 2, "Unexpected captured channel layout");

        if (sbr) {
            require(read_bits(5) == 2, "Unexpected captured core object type");
        }

        require(read_bits(3) == 4, "Unexpected captured frame length flags");
        require(read_bits(3) == 0 && read_bits(8) == 255 && read_bits(1) == 0 && read_bits(1) == 0, "Unexpected captured frame layout");
        size_t payload_length = 0;
        uint32_t part = 0;

        do {
            part = read_bits(8);
            payload_length += part;
        } while (part == 255);

        require(payload_length <= packet.size(), "Captured payload exceeds its packet");
        std::vector<uint8_t> payload(payload_length);

        for (auto &byte: payload) {
            byte = static_cast<uint8_t>(read_bits(8));
        }

        while (bit < packet.size() * 8) {
            require(read_bits(1) == 0, "Nonzero captured padding");
        }

        const uint32_t rate = output_rate == 3 ? 48000 : 32000;
        compare(payload, rate, static_cast<uint8_t>(channels), sbr);
        require(LOASEncoder::encode(payload, rate, static_cast<uint8_t>(channels), sbr) == packet, "Encoded packet differs from the original recording");
        position += length;
        frames++;
    }

    require(frames > 0, "Empty captured recording");
    std::printf("LOAS_RECORDING frames=%u bytes=%zu checksum=%016llx\n", frames, data.size(), static_cast<unsigned long long>(output_checksum));
}

std::vector<std::vector<uint8_t>> benchmark_inputs() {
    std::vector<std::vector<uint8_t>> result;

    for (const size_t size: {96U, 128U, 192U, 254U, 255U, 256U, 320U, 360U, 384U, 480U, 512U, 520U, 576U, 640U, 768U, 1024U}) {
        std::vector<uint8_t> input(size);

        for (auto &byte: input) {
            byte = static_cast<uint8_t>(next_random());
        }

        result.push_back(std::move(input));
    }

    return result;
}

uint64_t encode_batch(const Encode encode, const std::vector<std::vector<uint8_t>> &inputs) {
    uint64_t checksum = 0;

    for (unsigned repeat = 0; repeat < 2; repeat++) {
        for (const auto &input: inputs) {
            const auto packet = encode(input, 48000, 2, true);
            checksum += packet.size() + packet.front() + packet.back();
        }
    }

    return checksum;
}

void benchmark(const Encode encode, const unsigned iterations, const char *path) {
    const auto inputs = benchmark_inputs();
    FILE *trace = std::fopen(path, "w");
    require(trace != nullptr, "Could not open benchmark trace");
    const int policy = sched_getscheduler(0);
    sched_param previous{};
    require(policy >= 0 && sched_getparam(0, &previous) == 0, "Could not read scheduling policy");
    const sched_param benchmark_policy{.sched_priority = 18};
    uint64_t checksum = 0;

    for (unsigned index = 0; index < iterations; index++) {
        require(sched_setscheduler(0, SCHED_RR, &benchmark_policy) == 0, "Could not set bounded benchmark scheduling");
        rusage before{};
        rusage after{};
        getrusage(RUSAGE_SELF, &before);
        const auto start = std::chrono::steady_clock::now();
        checksum += encode_batch(encode, inputs);
        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count();
        getrusage(RUSAGE_SELF, &after);
        require(sched_setscheduler(0, policy, &previous) == 0, "Could not restore scheduling policy");
        require(ns < 25000000, "Benchmark region exceeded its scheduling bound");
        std::fprintf(trace, "%u %lld %ld\n", index, static_cast<long long>(ns), after.ru_nivcsw - before.ru_nivcsw);
        usleep(1000);
    }

    std::fclose(trace);
    std::printf("LOAS_BENCH packets=%u checksum=%llu\n", iterations * 32, static_cast<unsigned long long>(checksum));
}

void allocations() {
#if defined(LOAS_COUNT_ALLOCATIONS)
    const auto inputs = benchmark_inputs();
    std::array<size_t, 2> counts{};
    std::array<uint64_t, 2> checksums{};
    const std::array<Encode, 2> encoders{reference_loas_encode, LOASEncoder::encode};

    for (size_t index = 0; index < encoders.size(); index++) {
        allocation_count = 0;
        count_allocations = true;
        checksums[index] = encode_batch(encoders[index], inputs);
        count_allocations = false;
        counts[index] = allocation_count;
    }

    require(checksums[0] == checksums[1], "Allocation comparison output changed");
    require(counts[1] == 32, "Complete packet encoding requires more than one allocation");
    std::printf("LOAS_ALLOC reference=%zu candidate=%zu packets=32 checksum=%llu\n", counts[0], counts[1], static_cast<unsigned long long>(checksums[0]));
#else
    throw std::runtime_error("Allocation instrumentation is not enabled");
#endif
}
}

int main(const int argc, char **argv) {
    try {
        if (argc == 1) {
            quality();
        } else if (argc == 3 && std::string_view(argv[1]) == "--recording") {
            recording(argv[2]);
        } else if (argc == 2 && std::string_view(argv[1]) == "--allocations") {
            allocations();
        } else if (argc == 5 && std::string_view(argv[1]) == "--bench") {
            const std::string_view variant(argv[2]);
            require(variant == "reference" || variant == "candidate", "Unknown benchmark variant");
            const auto iterations = std::strtoul(argv[3], nullptr, 10);
            require(iterations >= 10 && iterations <= 1000, "Benchmark iterations out of range");
            benchmark(variant == "candidate" ? LOASEncoder::encode : reference_loas_encode, static_cast<unsigned>(iterations), argv[4]);
        } else {
            throw std::runtime_error("Unexpected arguments");
        }
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
