#include "tuner_handler.h"
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <vector>
#include <unistd.h>

namespace {
std::vector<uint32_t> tuned_frequencies;
bool tune_success = true;

void require(const bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void prepare(TunerHandler &tuner, const uint32_t frequency) {
    // Hardware initialization is wrapped out; the receive thread never starts.
    tuner.initialized = true;
    tuner.initialization_failed = false;
    tuner.frequency = frequency;
    tuned_frequencies.clear();
    tune_success = true;
}

void receive_ensemble(TunerHandler &tuner, const bool synced) {
    tuner.ensemble_status.ensemble_id = 0x10BC;
    tuner.ensemble_status.service_count = 2;
    tuner.ensemble_status.services_found = 2;
    tuner.ensemble_label = "Test Ensemble";
    tuner.signal_status.ofdm_lock = synced;
    tuner.signal_status.fec_lock = synced;
    tuner.signal_status.fec_sync = synced;
}

void test_seek_stays_on_received_ensemble() {
    TunerHandler tuner(100000000 + static_cast<int>(getpid()), nullptr);
    prepare(tuner, 174928);
    TunerHandler::ScanResult stored;
    stored.channel = "5A";
    stored.frequency = 174928;
    tuner.scan_results.push_back(stored);
    require(tuner.seek_up(), "Seek up was rejected");
    require(!tuner.seek_down() && !tuner.start_scan("full"), "A second operation overlapped the seek");
    require(!tuner.set_frequency(178352) && !tuner.set_service(0xD210), "Tuning or station selection interrupted the seek");
    tuner.scan_step();
    require(tuned_frequencies == std::vector<uint32_t>{176640}, "Seek did not begin at the next channel");
    receive_ensemble(tuner, false);
    tuner.scan_step();
    require(tuner.get_scan_state() == "Scanning", "An unsynchronized ensemble ended the seek");
    receive_ensemble(tuner, true);
    tuner.scan_step();
    require(tuner.get_scan_state() == "Completed", "Received ensemble did not finish the seek");
    require(tuner.get_frequency() == 176640, "Seek restored the previous frequency");
    require(tuner.scan_results.size() == 1, "Seek replaced previous autostore results");

    for (unsigned index = 0; index < 5; index++) {
        tuner.scan_step();
    }

    require(tuned_frequencies.size() == 1, "Seek continued after finding an ensemble");
    require(tuner.get_service().id == 0, "Seek selected a programme without a request");
}

void test_seek_skips_empty_channels_and_wraps() {
    TunerHandler tuner(100000000 + static_cast<int>(getpid()), nullptr);
    prepare(tuner, 174928);
    require(tuner.seek_down(), "Seek down was rejected");
    tuner.scan_step();
    require(tuner.get_frequency() == 239200, "Downward seek did not wrap at the band boundary");
    tuner.scan_frequency_started = std::chrono::steady_clock::now() - std::chrono::seconds(2);
    tuner.scan_step();
    tuner.scan_step();
    require(tuner.get_frequency() == 237488, "Downward seek did not skip an empty channel");
    receive_ensemble(tuner, true);
    tuner.scan_step();
    require(tuner.get_scan_state() == "Completed" && tuner.get_frequency() == 237488, "Downward seek did not stay on its result");
}

void test_seek_metadata_timeout() {
    TunerHandler tuner(100000000 + static_cast<int>(getpid()), nullptr);
    prepare(tuner, 239200);
    require(tuner.seek_up(), "Seek up at the band boundary was rejected");
    tuner.scan_step();
    require(tuner.get_frequency() == 174928, "Upward seek did not wrap at the band boundary");
    receive_ensemble(tuner, true);
    tuner.ensemble_label.clear();
    tuner.scan_ensemble_seen_valid = true;
    tuner.scan_ensemble_seen = std::chrono::steady_clock::now();
    tuner.scan_step();
    require(tuner.get_scan_state() == "Scanning", "Seek did not wait for metadata");
    tuner.scan_ensemble_seen -= std::chrono::seconds(2);
    tuner.scan_step();
    require(tuner.get_scan_state() == "Completed", "Missing metadata prevented a synchronized seek result");
}

void test_seek_cancel_and_failure() {
    TunerHandler tuner(100000000 + static_cast<int>(getpid()), nullptr);
    prepare(tuner, 174928);
    require(tuner.seek_up(), "Seek up was rejected");
    tuner.scan_step();
    require(tuner.stop_seek() && tuner.get_scan_state() == "Stopping", "StopSeek did not acknowledge cancellation");
    tuner.scan_step();
    require(tuner.get_scan_state() == "Cancelled" && tuner.get_frequency() == 176640, "Cancellation restored or changed the tuned frequency");
    require(!tuner.stop_seek() && tuned_frequencies.size() == 1, "Cancellation left a running seek");
    require(tuner.seek_down(), "A cancelled seek prevented another seek");
    tune_success = false;
    tuner.scan_step();
    require(tuner.get_scan_state() == "Failed" && !tuner.scan_active.load(), "Tuning failure was reported as a successful seek");
}

void test_seek_stops_after_one_band() {
    TunerHandler tuner(100000000 + static_cast<int>(getpid()), nullptr);
    prepare(tuner, 178352);
    require(tuner.seek_up(), "Seek up was rejected");

    for (size_t index = 0; index < DAB_CHANNELS.size(); index++) {
        tuner.scan_step();
        tuner.scan_frequency_started = std::chrono::steady_clock::now() - std::chrono::seconds(5);
        tuner.scan_step();
    }

    tuner.scan_step();
    require(tuner.get_scan_state() == "NotFound", "An empty band did not finish with NotFound");
    require(tuned_frequencies.size() == DAB_CHANNELS.size(), "Seek exceeded or skipped a full band");
    require(tuner.get_frequency() == 178352, "Seek did not test the initial channel last");
}

#if DAB_ENABLE_FULL_SCAN
void test_autostore_still_restores_frequency() {
    TunerHandler tuner(100000000 + static_cast<int>(getpid()), nullptr);
    prepare(tuner, 178352);
    require(tuner.start_scan("full"), "Full scan was rejected");
    require(!tuner.stop_seek(), "StopSeek cancelled an unrelated full scan");
    tuner.scan_step();
    require(tuner.get_frequency() == 174928, "Full scan did not begin at the first channel");
    require(tuner.stop_scan(), "Full scan cancellation failed");
    tuner.scan_step();
    require(tuner.get_scan_state() == "Cancelled" && tuner.get_frequency() == 178352, "Full scan no longer restores its original frequency");
}
#endif
}

extern "C" bool __wrap__ZNK11TunerHelper8power_upEv(TunerHelper *) {
    return false;
}

extern "C" bool __wrap__ZN11TunerHelper13set_frequencyEj(TunerHelper *, const uint32_t frequency) {
    tuned_frequencies.push_back(frequency);
    return tune_success;
}

int main() {
    try {
        test_seek_stays_on_received_ensemble();
        test_seek_skips_empty_channels_and_wraps();
        test_seek_metadata_timeout();
        test_seek_cancel_and_failure();
        test_seek_stops_after_one_band();
#if DAB_ENABLE_FULL_SCAN
        test_autostore_still_restores_frequency();
#endif
        std::cout << "Seek tests passed" << std::endl;
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
}
