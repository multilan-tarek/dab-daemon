#include "mot_decoder.h"
#include <iostream>
#include <stdexcept>

namespace {
void require(const bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

uint16_t calculate_crc(const std::vector<uint8_t> &data) {
    uint16_t value = 0xFFFF;

    for (const auto byte: data) {
        value ^= static_cast<uint16_t>(byte) << 8;

        for (int bit = 0; bit < 8; bit++) {
            value = value & 0x8000 ? static_cast<uint16_t>((value << 1) ^ 0x1021) : static_cast<uint16_t>(value << 1);
        }
    }

    return static_cast<uint16_t>(~value);
}

std::vector<uint8_t> make_group(const uint8_t type, const uint16_t id, const uint16_t segment, const bool last, const uint8_t continuity, const std::vector<uint8_t> &data) {
    std::vector<uint8_t> group{
        static_cast<uint8_t>(0x70 | type), static_cast<uint8_t>(continuity << 4),
        static_cast<uint8_t>((segment >> 8) | (last ? 0x80 : 0)), static_cast<uint8_t>(segment),
        0x12, static_cast<uint8_t>(id >> 8), static_cast<uint8_t>(id),
        static_cast<uint8_t>(data.size() >> 8), static_cast<uint8_t>(data.size())};

    group.insert(group.end(), data.begin(), data.end());

    const auto checksum = calculate_crc(group);

    group.push_back(static_cast<uint8_t>(checksum >> 8));
    group.push_back(static_cast<uint8_t>(checksum));

    return group;
}

std::vector<uint8_t> make_header(const size_t body_size) {
    // ContentName "test", JPEG, TriggerTime NOW.
    std::vector<uint8_t> header{0, 0, 0, 0, 0, 4, 1, 0xCC, 5, 0, 't', 'e', 's', 't', 0x85, 0, 0, 0, 0};

    header[0] = static_cast<uint8_t>(body_size >> 20);
    header[1] = static_cast<uint8_t>(body_size >> 12);
    header[2] = static_cast<uint8_t>(body_size >> 4);
    header[3] = static_cast<uint8_t>((body_size << 4) | (header.size() >> 9));
    header[4] = static_cast<uint8_t>(header.size() >> 1);
    header[5] |= static_cast<uint8_t>((header.size() & 1) << 7);

    return header;
}

void test_objects() {
    const std::vector<uint8_t> first{1, 2, 3};
    const std::vector<uint8_t> last{4, 5, 6};
    const auto header = make_header(6);
    std::vector<MOTDecoder::Object> objects;
    MOTDecoder decoder([&](const auto &object) {
        objects.push_back(object);
    });

    decoder.process_group(make_group(4, 7, 1, true, 5, last));
    decoder.process_group(make_group(3, 7, 0, true, 2, header));
    decoder.process_group(make_group(4, 7, 0, false, 6, first));
    require(objects.size() == 1 && objects.back().body == std::vector<uint8_t>({1, 2, 3, 4, 5, 6}), "MOT carousel discarded the previously received tail");

    decoder.process_group(make_group(3, 7, 0, true, 3, header));
    decoder.process_group(make_group(4, 7, 0, false, 7, first));
    decoder.process_group(make_group(4, 7, 1, true, 8, last));
    require(objects.size() == 1, "Repeated MOT object must not be emitted again");

    decoder.reset();
    objects.clear();
    decoder.process_group(make_group(3, 7, 0, true, 1, header));
    decoder.process_group(make_group(4, 7, 0, false, 15, first));
    decoder.process_group(make_group(3, 7, 0, true, 2, header));
    decoder.process_group(make_group(4, 7, 1, true, 0, last));
    require(objects.size() == 1, "Repeated MOT header discarded body segments");

    decoder.reset();
    objects.clear();
    decoder.process_group(make_group(3, 8, 0, true, 1, header));
    decoder.process_group(make_group(4, 7, 0, false, 1, first));
    decoder.process_group(make_group(4, 8, 1, true, 2, last));
    require(objects.empty(), "MOT mixed segments from different TransportIds");

    auto corrupted = make_group(4, 8, 0, false, 3, first);
    corrupted.back() ^= 1;
    decoder.process_group(corrupted);
    require(objects.empty(), "MOT accepted a corrupted group");
    decoder.process_group(make_group(4, 8, 0, false, 4, first));
    require(objects.size() == 1, "MOT failed to recover a missing segment");
}

std::vector<uint8_t> make_directory(const bool with_object) {
    std::vector<uint8_t> directory(13, 0);

    if (with_object) {
        directory[5] = 1;
        directory.push_back(0);
        directory.push_back(7);

        const auto header = make_header(3);

        directory.insert(directory.end(), header.begin(), header.end());
    }

    directory[3] = static_cast<uint8_t>(directory.size());
    return directory;
}

void test_directories() {
    std::vector<MOTDecoder::Object> objects;
    std::vector<uint16_t> removed;
    MOTDecoder decoder([&](const auto &object) {
        objects.push_back(object);
    },
        [&](const uint16_t transport_id) {
            removed.push_back(transport_id);
        });
    const auto directory = make_directory(true);
    const std::vector<uint8_t> first(directory.begin(), directory.begin() + 10);
    const std::vector<uint8_t> last(directory.begin() + 10, directory.end());

    decoder.process_group(make_group(4, 7, 0, true, 1, {1, 2, 3}));
    decoder.process_group(make_group(6, 100, 1, true, 4, last));
    decoder.process_group(make_group(6, 100, 0, false, 5, first));
    require(objects.size() == 1, "MOT directory carousel discarded its tail");

    decoder.process_group(make_group(6, 100, 0, false, 6, first));
    decoder.process_group(make_group(6, 100, 1, true, 7, last));
    decoder.process_group(make_group(6, 101, 0, true, 8, directory));
    require(objects.size() == 1, "Repeated directory re-emitted an unchanged object");

    decoder.process_group(make_group(6, 102, 0, true, 9, make_directory(false)));
    require(removed == std::vector<uint16_t>{7}, "Updated directory did not remove an old object");
    decoder.process_group(make_group(6, 100, 0, false, 10, first));
    decoder.process_group(make_group(6, 100, 1, true, 11, last));
    require(objects.size() == 1, "Old directory repetition restored a removed object");
}

}

int main() {
    try {
        test_objects();
        test_directories();
        std::cout << "MOT object and directory carousel tests passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
