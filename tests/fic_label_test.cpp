#include "fic_decoder.h"
#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace {
void require(const bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

std::vector<uint8_t> bytes(const std::string &value) {
    return {value.begin(), value.end()};
}

uint64_t component_key(const uint32_t service_id, const bool data_service = false, const uint8_t component_id = 0) {
    return static_cast<uint64_t>(data_service) << 36 | static_cast<uint64_t>(service_id) << 4 | component_id;
}

std::vector<uint8_t> identifier(const uint8_t extension, const uint32_t service_id, const bool data_service = false, const uint8_t component_id = 0, const uint8_t application = 0) {
    std::vector<uint8_t> result;

    if (extension == 4 || extension == 6) {
        result.push_back(static_cast<uint8_t>((data_service ? 0x80 : 0) | component_id));
    }

    const size_t length = extension == 5 || data_service ? 4 : 2;

    for (size_t index = 0; index < length; index++) {
        result.push_back(static_cast<uint8_t>(service_id >> ((length - index - 1) * 8)));
    }

    if (extension == 6) {
        result.push_back(application);
    }

    return result;
}

struct Receiver {
    FICDecoder::Ensemble ensemble;
    std::map<uint16_t, FICDecoder::Service> services;
    std::map<uint64_t, FICDecoder::ServiceComponent> components;
    size_t service_events = 0;
    FICDecoder decoder;

    Receiver()
        : decoder([this](const FICDecoder::Ensemble &value) {
              ensemble = value;
          },
              nullptr,
              [this](const FICDecoder::Service &value) {
                  services[value.id] = value;
                  service_events++;
              },
              nullptr,
              [this](const FICDecoder::ServiceComponent &value) {
                  components[component_key(value.service_id, value.data_service, value.id)] = value;
              },
              nullptr,
              nullptr) {
        configure();
    }

    void fig(const uint8_t type, const std::vector<uint8_t> &data) {
        require(data.size() <= 29, "Test FIG does not fit a FIB");
        std::vector<uint8_t> fib(32, 0xFF);
        fib[0] = static_cast<uint8_t>(type << 5 | data.size());
        std::ranges::copy(data, fib.begin() + 1);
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
        decoder.process(fib);
    }

    void configure() {
        fig(0, {0, 0x10, 0xBC, 0, 0});
        fig(0, {9, 0, 0xE0, 1});
        fig(0, {1, 40, 0, 0x84, 96});
        fig(0, {2, 0xD2, 0x10, 1, 63, 42});
    }

    void basic(const uint8_t extension, const std::vector<uint8_t> &id, const std::vector<uint8_t> &label, const uint16_t flags = 0xE000, const uint8_t charset = 0) {
        require(label.size() <= 16, "Test basic label is too long");
        std::vector<uint8_t> data{static_cast<uint8_t>(charset << 4 | extension)};
        data.insert(data.end(), id.begin(), id.end());
        data.insert(data.end(), label.begin(), label.end());
        data.resize(1 + id.size() + 16, 0);
        data.push_back(static_cast<uint8_t>(flags >> 8));
        data.push_back(static_cast<uint8_t>(flags));
        fig(1, data);
    }

    void extended(
        const uint8_t extension,
        const std::vector<uint8_t> &id,
        const std::vector<uint8_t> &label,
        const bool toggle = false,
        const uint8_t segment_index = 0,
        const uint8_t segment_count = 0,
        const bool utf16 = false,
        const bool version = true,
        const uint16_t flags = 0,
        const uint8_t text_control = 0
    ) {
        std::vector<uint8_t> data{static_cast<uint8_t>((toggle ? 0x80 : 0) | segment_index << 4 | (version ? 8 : 0) | extension)};
        data.insert(data.end(), id.begin(), id.end());

        if (segment_index == 0) {
            data.push_back(static_cast<uint8_t>((utf16 ? 0x80 : 0) | segment_count << 4 | text_control));

            if (!version) {
                data.push_back(static_cast<uint8_t>(flags >> 8));
                data.push_back(static_cast<uint8_t>(flags));
            }
        }

        data.insert(data.end(), label.begin(), label.end());
        fig(2, data);
    }
};

void test_modern_names_and_basic_short_labels() {
    Receiver receiver;
    const auto id = identifier(1, 0xD210);
    receiver.basic(1, id, bytes("Legacy Radio"));
    receiver.extended(1, id, bytes("München 東京"));
    require(receiver.services.at(0xD210).label == "München 東京", "Modern FIG 2 lost the first two text bytes");
    require(receiver.services.at(0xD210).short_label == "Leg", "Modern label lost the FIG 1 short name");
    require(receiver.components.at(component_key(0xD210)).label == "München 東京", "Primary component retained the old station name");
    const size_t events = receiver.service_events;
    receiver.extended(1, id, bytes("München 東京"));
    receiver.basic(1, id, bytes("Legacy Radio"));
    require(receiver.service_events == events, "Repeated labels emitted duplicate service updates");
    receiver.basic(1, id, bytes("New short name"));
    require(receiver.services.at(0xD210).label == "München 東京" && receiver.services.at(0xD210).short_label == "New", "FIG 1 overwrote the modern name or failed to update its short name");

    Receiver late_basic;
    late_basic.extended(1, id, bytes("Énergie 🎵"));
    late_basic.basic(1, id, bytes("Energy"));
    require(late_basic.services.at(0xD210).label == "Énergie 🎵" && late_basic.services.at(0xD210).short_label == "Ene", "Late FIG 1 did not supply the abbreviated name");
}

void test_segments_split_unicode_and_arrive_out_of_order() {
    Receiver receiver;
    const auto id = identifier(1, 0xD210);
    const auto label = bytes("ÄÖÜé東京🎵");
    const std::vector<uint8_t> first(label.begin(), label.begin() + 7);
    const std::vector<uint8_t> second(label.begin() + 7, label.end());
    receiver.extended(1, id, second, false, 1);
    require(receiver.services.empty(), "Continuation was published without the first segment");
    receiver.extended(1, id, first, false, 0, 1);
    require(receiver.services.at(0xD210).label == "ÄÖÜé東京🎵", "A split UTF-8 character was decoded before reassembly");

    receiver.extended(1, id, bytes("Neuer "), true, 0, 1);
    receiver.basic(1, id, bytes("Fallback"));
    require(receiver.services.at(0xD210).label == "ÄÖÜé東京🎵", "Incomplete replacement discarded the last complete label");
    receiver.extended(1, id, bytes("Sender"), true, 1);
    require(receiver.services.at(0xD210).label == "Neuer Sender", "Toggle replacement did not complete");

    const auto utf16 = std::vector<uint8_t>{0x67, 0x71, 0x4E, 0xAC, 0, 0x20, 0, 'M', 0, 0xFC};
    receiver.extended(1, id, {utf16.begin(), utf16.begin() + 3}, false, 0, 1, true);
    receiver.extended(1, id, {utf16.begin() + 3, utf16.end()}, false, 1, 0, true);
    require(receiver.services.at(0xD210).label == "東京 Mü", "Split UTF-16 code unit was not reassembled");

    receiver.extended(1, id, {}, true, 0, 1);
    receiver.extended(1, id, bytes("Second segment"), true, 1);
    require(receiver.services.at(0xD210).label == "Second segment", "A metadata-only first segment was rejected");
}

void test_legacy_labels_select_characters() {
    Receiver receiver;
    const auto id = identifier(1, 0xD210);
    receiver.basic(1, id, {'R', 0x80});
    require(receiver.services.at(0xD210).label == "Rá", "EBU Latin label support regressed");
    receiver.extended(1, id, bytes("München 東京"), false, 0, 0, false, false, 0xC0C0);
    require(receiver.services.at(0xD210).short_label == "Mü東京", "Legacy abbreviation split multi-byte UTF-8 characters");
    receiver.extended(1, id, {0x67, 0x71, 0x4E, 0xAC, 0, 'M', 0, 0xFC}, true, 0, 0, true, false, 0xC000);
    require(receiver.services.at(0xD210).short_label == "東京", "Legacy UTF-16 abbreviation was not decoded");

    Receiver utf8_basic;
    utf8_basic.basic(1, id, bytes("ÄBC"), 0x8000, 15);
    require(utf8_basic.services.at(0xD210).short_label == "Ä", "UTF-8 basic abbreviation selected bytes instead of characters");
}

void test_all_label_identifiers() {
    Receiver receiver;
    receiver.basic(0, identifier(0, 0x10BC), bytes("Multiplex"));
    receiver.extended(0, identifier(0, 0x10BC), bytes("Réseau 東京"));
    require(receiver.ensemble.label == "Réseau 東京" && receiver.ensemble.short_label == "Mul", "Extended ensemble name was not published");
    receiver.extended(4, identifier(4, 0xD210), bytes("Français"));
    receiver.extended(6, identifier(6, 0xD210, false, 0, 2), bytes("Bilder 東京"));
    require(receiver.components.at(component_key(0xD210)).label == "Français", "Extended component name was not published");
    require(receiver.components.at(component_key(0xD210)).application_labels == std::vector<std::string>{"Bilder 東京"}, "Extended X-PAD application name was not published");

    receiver.extended(5, identifier(5, 0xE1D21001), bytes("Données"));
    receiver.fig(0, {0x22, 0xE1, 0xD2, 0x10, 1, 1, 0x45, 42});
    require(receiver.components.at(component_key(0xE1D21001, true)).label == "Données", "Data service did not inherit its extended name");
    receiver.extended(4, identifier(4, 0xE1D21001, true, 3), bytes("日本語"));
    receiver.extended(6, identifier(6, 0xE1D21001, true, 3, 4), bytes("Images"));
    require(receiver.components.at(component_key(0xE1D21001, true, 3)).label == "日本語", "32-bit component identifier was decoded incorrectly");
    require(receiver.components.at(component_key(0xE1D21001, true, 3)).application_labels == std::vector<std::string>{"Images"}, "32-bit application label used the wrong component");
}

void test_combining_characters_and_direction() {
    Receiver receiver;
    const auto id = identifier(1, 0xD210);
    receiver.extended(1, id, bytes("Cafe\u0301 🎵"), false, 0, 0, false, true, 0, 3);
    require(receiver.services.at(0xD210).label == "Cafe\u0301 🎵", "Combining or non-BMP UTF-8 characters were altered");
    receiver.extended(1, id, bytes("ABC שלום"), true, 0, 0, false, true, 0, 12);
    require(receiver.services.at(0xD210).label == "\u2067ABC שלום\u2069", "RTL base direction was not retained in the UTF-8 string");
    receiver.extended(1, id, bytes("Radio שלום"), false, 0, 0, false, true, 0, 8);
    require(receiver.services.at(0xD210).label == "\u2066Radio שלום\u2069", "LTR base direction was not retained for mixed text");
}

void test_invalid_unicode_preserves_last_valid_name() {
    Receiver receiver;
    const auto id = identifier(1, 0xD210);
    receiver.extended(1, id, bytes("Gültiger Sender"));

    for (const std::vector<uint8_t> &invalid: std::vector<std::vector<uint8_t>>{
             {0xC0, 0xAF},
             {0xE0, 0x80, 0xAF},
             {0xF0, 0x80, 0x80, 0xAF},
             {0xC3, 'A'},
             {0xC3},
             {0xED, 0xA0, 0x80},
             {0xF4, 0x90, 0x80, 0x80},
             {0xF5, 0x80, 0x80, 0x80},
             {'A', 0, 'B'},
             {'A', '\n', 'B'},
         }) {
        receiver.extended(1, id, invalid, true);
        require(receiver.services.at(0xD210).label == "Gültiger Sender", "Malformed UTF-8 replaced a valid service name");
    }

    for (const std::vector<uint8_t> &invalid: std::vector<std::vector<uint8_t>>{
             {0xD8, 0},
             {0xDC, 0},
             {0, 'A', 0},
             {0, 'A', 0, 0, 0, 'B'},
         }) {
        receiver.extended(1, id, invalid, true, 0, 0, true);
        require(receiver.services.at(0xD210).label == "Gültiger Sender", "Malformed BMP UTF-16 replaced a valid service name");
    }
}

void test_bounds_version_changes_and_reset() {
    Receiver receiver;
    const auto id = identifier(1, 0xD210);
    receiver.extended(1, id, bytes("Valid"));
    receiver.extended(1, id, bytes("Invalid index"), true, 2);
    receiver.extended(1, id, bytes("Invalid count"), true, 0, 2);
    receiver.extended(1, id, std::vector<uint8_t>(20, 'A'), true, 0, 1);
    receiver.extended(1, id, std::vector<uint8_t>(13, 'B'), true, 1);
    require(receiver.services.at(0xD210).label == "Valid", "Invalid segment bounds or oversized label replaced a valid name");

    receiver.extended(1, id, bytes("New "), false, 0, 1);
    receiver.extended(1, id, bytes("Mixed"), false, 1, 0, false, false);
    require(receiver.services.at(0xD210).label == "Valid", "Segments with different FIG 2 versions were mixed");
    receiver.extended(1, id, bytes("Name"), false, 1);
    receiver.extended(1, id, bytes("New "), false, 0, 1);
    require(receiver.services.at(0xD210).label == "New Name", "Version change did not reset segment assembly");

    const auto longest = bytes("ÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄ");
    receiver.extended(1, id, {longest.begin(), longest.begin() + 17}, true, 0, 1);
    receiver.extended(1, id, {longest.begin() + 17, longest.end()}, true, 1);
    require(receiver.services.at(0xD210).label == "ÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄ", "Valid maximum-size label was rejected");
    receiver.decoder.reset();
    receiver.configure();
    receiver.basic(1, id, bytes("After reset"));
    require(receiver.services.at(0xD210).label == "After reset", "Reset retained extended-label priority from the previous ensemble");
}
}

int main() {
    try {
        test_modern_names_and_basic_short_labels();
        test_segments_split_unicode_and_arrive_out_of_order();
        test_legacy_labels_select_characters();
        test_all_label_identifiers();
        test_combining_characters_and_direction();
        test_invalid_unicode_preserves_last_valid_name();
        test_bounds_version_changes_and_reset();
        std::cout << "FIC Unicode label tests passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
