#ifdef SPI_COMPARE_REFERENCE
#define SPIDecoder ReferenceSPIDecoder
#include "reference_spi_decoder.h"
#undef SPIDecoder
#undef SPI_DECODER_H
#endif
#include "../src/decoder/spi_decoder.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <sched.h>
#include <sys/resource.h>
#include <time.h>
#include <stdexcept>
#include <string>
#include <type_traits>

#ifdef SPI_COUNT_ALLOCATIONS
static uint64_t allocation_count = 0;
static bool count_allocations = false;

void *operator new(const std::size_t size) {
    if (count_allocations) {
        allocation_count++;
    }
    if (void *memory = std::malloc(size == 0 ? 1 : size)) {
        return memory;
    }
    throw std::bad_alloc();
}

void operator delete(void *memory) noexcept {
    std::free(memory);
}

void operator delete(void *memory, std::size_t) noexcept {
    std::free(memory);
}
#endif

namespace {
using Bytes = std::vector<uint8_t>;

void require(const bool valid, const char *message) {
    if (!valid) {
        throw std::runtime_error(message);
    }
}

Bytes bytes(const std::string &text) {
    return {text.begin(), text.end()};
}

Bytes item(const uint8_t tag, const Bytes &value) {
    Bytes result{tag};
    if (value.size() < 254) {
        result.push_back(static_cast<uint8_t>(value.size()));
    } else {
        require(value.size() <= 65535, "Fixture length");
        result.insert(result.end(), {0xfe, static_cast<uint8_t>(value.size() >> 8), static_cast<uint8_t>(value.size())});
    }
    result.insert(result.end(), value.begin(), value.end());
    return result;
}

void append(Bytes &target, const Bytes &value) {
    target.insert(target.end(), value.begin(), value.end());
}

Bytes text_node(const uint8_t tag, const std::string &value) {
    return item(tag, item(1, bytes(value)));
}

Bytes bearer(const unsigned id) {
    return {0x40, 0xe0, 0x10, 0xbc, static_cast<uint8_t>(id >> 8), static_cast<uint8_t>(id)};
}

Bytes timestamp(const unsigned day) {
    const uint32_t value = day << 14;
    return {static_cast<uint8_t>(value >> 24), static_cast<uint8_t>(value >> 16), static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value)};
}

Bytes membership(const unsigned index) {
    Bytes value = item(0x80, bytes("crid://test/group" + std::to_string(index)));
    append(value, item(0x81, {0, 0, static_cast<uint8_t>(index)}));
    append(value, item(0x82, {0, static_cast<uint8_t>(index)}));
    return item(0x17, value);
}

Bytes service_information(const unsigned count, const unsigned revision = 0) {
    Bytes root;
    for (unsigned index = 0; index < count; index++) {
        Bytes value = item(0x29, item(0x80, bearer(index + 1)));
        append(value, text_node(0x10, "Station " + std::to_string(index)));
        append(value, text_node(0x12, "Long station name for catalogue " + std::to_string(index + revision)));
        append(value, text_node(0x1a, "Station description retained across programme and group updates"));
        for (unsigned image = 0; image < 6; image++) {
            Bytes media = item(0x80, bytes("image/png"));
            append(media, item(0x82, bytes("https://test/station/" + std::to_string(index) + "/logo/" + std::to_string(image) + ".png")));
            append(media, item(0x83, {4}));
            append(media, item(0x84, {0, 128}));
            append(media, item(0x85, {0, 128}));
            append(value, item(0x2b, media));
        }
        append(root, item(0x28, value));
    }
    return item(3, root);
}

Bytes programme_information(const unsigned count, const unsigned revision = 0) {
    Bytes schedule;
    for (unsigned index = 0; index < count; index++) {
        Bytes value = item(0x80, bytes("crid://test/programme" + std::to_string(index)));
        append(value, item(0x81, {0, 0, static_cast<uint8_t>(index + 1)}));
        append(value, text_node(0x12, "Long programme title " + std::to_string(revision)));
        append(value, text_node(0x1b, "A complete programme description with enough text to require an allocation"));
        append(value, membership(index % 4));
        Bytes time = item(0x80, timestamp(40589));
        append(time, item(0x81, {0, 60}));
        append(value, item(0x19, item(0x2c, time)));
        append(schedule, item(0x1c, value));
    }
    return item(2, item(0x21, schedule));
}

Bytes group_information(const unsigned count, const unsigned revision = 0) {
    Bytes groups;
    for (unsigned index = 0; index < count; index++) {
        Bytes value = item(0x80, bytes("crid://test/group" + std::to_string(index)));
        append(value, item(0x81, {0, 0, static_cast<uint8_t>(index)}));
        append(value, text_node(0x12, "Programme group " + std::to_string(revision)));
        append(value, membership((index + 1) % 4));
        append(groups, item(0x23, value));
    }
    return item(2, item(0x20, groups));
}

template<typename Value>
void encode(Bytes &out, const Value &value) {
    if constexpr (std::is_integral_v<Value>) {
        const uint64_t number = static_cast<uint64_t>(value);
        for (unsigned shift = 0; shift < 64; shift += 8) {
            out.push_back(static_cast<uint8_t>(number >> shift));
        }
    } else if constexpr (std::is_same_v<Value, std::string>) {
        encode(out, value.size());
        out.insert(out.end(), value.begin(), value.end());
    } else if constexpr (requires { value.begin(); value.size(); }) {
        encode(out, value.size());
        for (const auto &entry: value) {
            encode(out, entry);
        }
    } else {
#define ENCODE_FIELD(name)                    \
    if constexpr (requires { value.name; }) { \
        encode(out, value.name);              \
    }
        ENCODE_FIELD(url)
        ENCODE_FIELD(path)
        ENCODE_FIELD(mime_type)
        ENCODE_FIELD(type)
        ENCODE_FIELD(width)
        ENCODE_FIELD(height)
        ENCODE_FIELD(service_id)
        ENCODE_FIELD(data_service)
        ENCODE_FIELD(component_id)
        ENCODE_FIELD(ecc)
        ENCODE_FIELD(ensemble_id)
        ENCODE_FIELD(id)
        ENCODE_FIELD(short_id)
        ENCODE_FIELD(index)
        ENCODE_FIELD(short_name)
        ENCODE_FIELD(medium_name)
        ENCODE_FIELD(long_name)
        ENCODE_FIELD(short_description)
        ENCODE_FIELD(long_description)
        ENCODE_FIELD(language)
        ENCODE_FIELD(start_time)
        ENCODE_FIELD(duration)
        ENCODE_FIELD(actual_time)
        ENCODE_FIELD(actual_duration)
        ENCODE_FIELD(genres)
        ENCODE_FIELD(multimedia)
        ENCODE_FIELD(memberships)
        ENCODE_FIELD(accepted)
        ENCODE_FIELD(root_tag)
        ENCODE_FIELD(services)
        ENCODE_FIELD(programmes)
        ENCODE_FIELD(programme_groups)
        ENCODE_FIELD(error)
#undef ENCODE_FIELD
    }
}

template<typename Decoder>
std::vector<Bytes> scenario() {
    std::vector<Bytes> events;
    bool reenter = false;
    Decoder *active = nullptr;
    Decoder decoder([&](const auto &services, const auto &programmes, const auto &groups) {
        Bytes snapshot;
        encode(snapshot, services);
        encode(snapshot, programmes);
        encode(snapshot, groups);
        events.push_back(snapshot);
        if (reenter) {
            reenter = false;
            active->reset();
            Bytes after;
            encode(after, services);
            encode(after, programmes);
            encode(after, groups);
            require(after == snapshot, "Reentrant callback changed its existing snapshot");
        }
    });
    active = &decoder;
    const auto process = [&](unsigned id, const std::string &name, unsigned type, const Bytes &data, const Bytes &expiry = Bytes{}) {
        const auto result = decoder.process(static_cast<uint16_t>(id), name, static_cast<uint16_t>(type), data, bearer(42), expiry);
        Bytes encoded;
        encode(encoded, result);
        events.push_back(encoded);
        return result;
    };
    require(process(10, "stations", 0, service_information(32)).services == 32, "SI fixture lost services");
    require(process(11, "schedule", 1, programme_information(64)).programmes == 64, "PI fixture lost programmes");
    require(process(12, "groups", 2, group_information(4)).programme_groups == 4, "GI fixture lost groups");
    process(21, "service-overlay", 0, service_information(8, 4));
    process(22, "group-overlay", 2, group_information(3, 5));
    process(23, "programme-overlay", 1, programme_information(3, 6));
    decoder.remove(21);
    decoder.remove(22);
    decoder.remove(23);
    process(13, "groups", 2, group_information(5, 1));
    process(11, "schedule", 1, programme_information(2, 2));
    process(10, "replacement", 1, programme_information(3, 3));
    process(10, "stations", 0, service_information(16, 2));
    process(13, "replacement", 1, programme_information(4, 4));
    process(14, "schedule", 1, programme_information(5, 5));
    process(10, "stations", 0, item(3, {}));
    process(15, "expiring", 0, service_information(7), timestamp(40588));
    process(25, "expiring-programmes", 1, programme_information(6), timestamp(40588));
    process(26, "expiring-groups", 2, group_information(6), timestamp(40588));
    decoder.expire(86399);
    decoder.expire(86400);
    decoder.expire(172860);
    process(10, "stations", 0, service_information(3));
    process(16, "empty-group", 2, item(2, {}));
    decoder.remove(16);
    decoder.remove(999);
    require(!process(17, "bad", 0, {3, 1}).accepted, "Malformed object accepted");
    require(!process(17, "wrong-root", 1, item(3, {})).accepted, "Wrong root accepted");
    require(!process(17, "unsupported", 4, item(2, {})).accepted, "Unsupported subtype accepted");
    process(18, "groups", 2, group_information(4));
    decoder.remove(18);
    reenter = true;
    process(19, "nested", 0, service_information(8));
    process(20, "after-reset", 1, programme_information(2));
    uint32_t random_state = 0x2943ca71;
    for (unsigned index = 0; index < 60; index++) {
        random_state = random_state * 1664525 + 1013904223;
        const unsigned type = random_state % 3;
        const unsigned count = (random_state >> 8) % 9;
        const unsigned id = 30 + (random_state >> 16) % 8;
        const auto data = type == 0 ? service_information(count, index) : type == 1 ? programme_information(count, index)
                                                                                    : group_information(count, index);
        process(id, "carousel-" + std::to_string(index % 4), type, data, index % 3 == 0 ? timestamp(40588) : Bytes{});
        if (index % 5 == 0) {
            decoder.remove(30 + index % 8);
        }
        if (index % 7 == 0) {
            decoder.expire(86400);
        }
        if (index % 11 == 0) {
            decoder.expire(172860);
        }
    }
    decoder.reset();
    return events;
}

uint64_t clock_ns() {
    timespec time{};
    clock_gettime(CLOCK_MONOTONIC, &time);
    return static_cast<uint64_t>(time.tv_sec) * 1000000000 + time.tv_nsec;
}

template<typename Decoder>
int benchmark(const unsigned iterations, const char *path) {
    uint64_t checksum = 0;
    Decoder decoder([&](const auto &services, const auto &programmes, const auto &groups) {
        checksum += services.size() * 31 + programmes.size() * 17 + groups.size() * 11;
        for (const auto &programme: programmes) {
            checksum += programme.long_name.size();
        }
    });
    require(decoder.process(10, "stations", 0, service_information(32)).accepted, "Benchmark SI");
    require(decoder.process(11, "schedule", 1, programme_information(24), bearer(42)).accepted, "Benchmark PI");
    require(decoder.process(12, "groups", 2, group_information(4)).accepted, "Benchmark GI");
    std::vector<Bytes> updates;
    for (unsigned index = 0; index < iterations; index++) {
        updates.push_back(programme_information(1, index));
    }
    auto *trace = std::fopen(path, "w");
    require(trace != nullptr, "Benchmark trace");
    const int policy = sched_getscheduler(0);
    sched_param priority{};
    require(policy >= 0 && sched_getparam(0, &priority) == 0, "Benchmark scheduler");
    const sched_param timed_priority{.sched_priority = 18};
    uint64_t total = 0;
#ifdef SPI_COUNT_ALLOCATIONS
    allocation_count = 0;
#endif
    for (unsigned index = 0; index < iterations; index++) {
#ifdef __sh__
        require(sched_setscheduler(0, SCHED_RR, &timed_priority) == 0, "Benchmark RR");
#endif
        rusage before{};
        rusage after{};
        getrusage(RUSAGE_THREAD, &before);
#ifdef SPI_COUNT_ALLOCATIONS
        count_allocations = true;
#endif
        const auto started = clock_ns();
        const auto result = decoder.process(20, "live", 1, updates[index], bearer(42));
        const auto duration = clock_ns() - started;
#ifdef SPI_COUNT_ALLOCATIONS
        count_allocations = false;
#endif
        getrusage(RUSAGE_THREAD, &after);
#ifdef __sh__
        require(sched_setscheduler(0, policy, &priority) == 0, "Benchmark restore");
        require(duration <= 25000000, "Benchmark operation exceeded25ms");
#endif
        require(result.accepted && result.programmes == 1, "Benchmark result");
        std::fprintf(trace, "%u %llu %ld\n", index, static_cast<unsigned long long>(duration), after.ru_nivcsw - before.ru_nivcsw);
        total += duration;
#ifdef __sh__
        const timespec pause{.tv_sec = 0, .tv_nsec = 1000000};
        nanosleep(&pause, nullptr);
#endif
    }
    std::fclose(trace);
#ifdef SPI_COUNT_ALLOCATIONS
    const auto allocations = allocation_count;
#else
    const uint64_t allocations = 0;
#endif
    std::printf("SPI_BENCH operations=%u duration_ns=%llu allocations=%llu checksum=%llu\n", iterations, static_cast<unsigned long long>(total), static_cast<unsigned long long>(allocations), static_cast<unsigned long long>(checksum));
    return 0;
}
}

int main(int argc, char **argv) {
    if (argc == 5 && std::string(argv[1]) == "--bench") {
        const unsigned iterations = std::strtoul(argv[3], nullptr, 10);
        require(iterations >= 10 && iterations <= 100, "Benchmark iteration limit");
#ifdef SPI_COMPARE_REFERENCE
        if (std::string(argv[2]) == "reference") {
            return benchmark<ReferenceSPIDecoder>(iterations, argv[4]);
        }
#endif
        require(std::string(argv[2]) == "candidate", "Unknown or unavailable benchmark variant");
        return benchmark<SPIDecoder>(iterations, argv[4]);
    }
    require(argc == 1, "Unknown test arguments");
    const auto candidate = scenario<SPIDecoder>();
#ifdef SPI_COMPARE_REFERENCE
    const auto reference = scenario<ReferenceSPIDecoder>();
    require(candidate == reference, "Complete callbacks or process results differ from the original");
#endif
    std::printf("SPI_AGGREGATE_PASS callbacks_and_results=%zu; replacements, empty objects, expiry, groups and reentrant snapshots checked\n", candidate.size());
}
