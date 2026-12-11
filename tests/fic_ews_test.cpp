#include "fic_decoder.h"

#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
void require(const bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void process_ews(FICDecoder &decoder, const uint8_t flags, const std::vector<uint8_t> &payload) {
    require(payload.size() <= 28, "EWS fixture exceeds FIB capacity");
    std::vector<uint8_t> fib(32, 0xFF);
    fib[0] = static_cast<uint8_t>(payload.size() + 1);
    fib[1] = static_cast<uint8_t>(15 | flags);
    std::ranges::copy(payload, fib.begin() + 2);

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

void test_trigger_in_both_minute_halves() {
    for (const uint8_t pd: {0x00, 0x20}) {
        FICDecoder decoder(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
        process_ews(decoder, pd, {0x48, 0xF5});

        const auto status = decoder.get_emergency_warning_status();
        require(status.supported && status.alerts.size() == 1, "FIG 0/15 trigger missing for a P/D value");

        const auto &alert = status.alerts.front();
        require(!alert.other_ensemble && alert.subchannel == 8, "Trigger subchannel or OE flag changed");
        require(alert.phase == "Trigger" && alert.stage == "Test" && alert.incident_id == 5 && alert.last, "Trigger fields changed");

        process_ews(decoder, pd, {0x48, 0xF5});
        require(decoder.get_emergency_warning_status() == status, "Repeated FIG duplicated or changed an alert");

        const auto sequence = decoder.get_emergency_warning_sequence();
        process_ews(decoder, pd, {0x48});
        require(decoder.get_emergency_warning_status() == status, "Truncated FIG changed an alert");
        require(decoder.get_emergency_warning_sequence() == sequence, "Truncated FIG counted as a valid update");
    }
}

void test_phases_and_heartbeat() {
    for (const uint8_t pd: {0x00, 0x20}) {
        FICDecoder decoder(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
        process_ews(decoder, pd, {0x08, 50, 0xF5});

        const auto status = decoder.get_emergency_warning_status();
        require(status.alerts.size() == 1, "Pre-trigger missing for a P/D value");
        require(status.alerts.front().phase == "Pre-trigger" && status.alerts.front().trigger_second_present && status.alerts.front().trigger_second == 50, "Pre-trigger time changed");

        process_ews(decoder, pd, {0x48, 0xF5});
        process_ews(decoder, pd, {0x88});
        const auto sustain = decoder.get_emergency_warning_status();
        require(sustain.alerts.size() == 1 && sustain.alerts.front().phase == "Sustain", "Sustain phase missing");

        process_ews(decoder, pd, {0xC8});
        const auto end = decoder.get_emergency_warning_status();
        require(end.alerts.size() == 1 && end.alerts.front().phase == "End", "End phase missing");

        process_ews(decoder, static_cast<uint8_t>(pd | 0x80), {});
        const auto heartbeat = decoder.get_emergency_warning_status();
        require(heartbeat.supported && heartbeat.alerts.empty(), "Heartbeat did not clear alerts for a P/D value");
    }
}

void test_oe_and_continuation_flags() {
    for (const uint8_t pd: {0x00, 0x20}) {
        FICDecoder decoder(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
        process_ews(decoder, pd, {0x48, 0xF5, 0x01, 0x01});
        process_ews(decoder, static_cast<uint8_t>(pd | 0x80), {0x48, 0xF5, 0x02, 0x02});

        const auto status = decoder.get_emergency_warning_status();
        require(status.alerts.size() == 1 && status.alerts.front().locations.size() == 2, "C/N continuation did not merge locations");

        process_ews(decoder, static_cast<uint8_t>(pd | 0x40), {0x12, 0x34, 0xF6});
        const auto other_status = decoder.get_emergency_warning_status();
        require(other_status.alerts.size() == 2, "Other-ensemble trigger missing for a P/D value");

        const auto other = std::ranges::find(other_status.alerts, true, &FICDecoder::EmergencyWarning::other_ensemble);
        require(other != other_status.alerts.end() && other->ensemble_id == 0x1234 && other->incident_id == 6, "OE flag or ensemble identity changed");

        process_ews(decoder, static_cast<uint8_t>(pd | 0xC0), {});
        require(decoder.get_emergency_warning_status() == other_status, "Other-ensemble heartbeat changed active alerts");
    }
}
}

int main() {
    try {
        test_trigger_in_both_minute_halves();
        test_phases_and_heartbeat();
        test_oe_and_continuation_flags();
        std::cout << "FIG 0/15 P/D, phase, OE and continuation tests passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
