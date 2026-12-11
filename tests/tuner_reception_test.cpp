#include "../src/handler/dbus_handler.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fcntl.h>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <unistd.h>

namespace {
std::atomic_bool power_ok = false;
std::atomic_bool frequency_ok = true;
std::atomic_uint powers = 0;
std::atomic_uint reads = 0;
std::atomic_uint usb_calls = 0;
std::atomic_uint opened = 255;

void require(const bool value, const char *message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

void prepare(TunerHandler &tuner) {
    tuner.initialized = true;
    tuner.initialization_failed = false;
    tuner.running = true;
    tuner.frequency = 197648;
    tuner.current_service_id = 54210;
    tuner.current_audio_component = 3;
    FICDecoder::Service service;
    service.id = 54210;
    service.label = "saved station";
    service.dab_plus = DAB_ENABLE_AAC;
    service.subchannel.id = 7;
    service.subchannel.bitrate = DAB_ENABLE_AUDIO ? 88 : 0;
    tuner.services.emplace(service.id, service);
    tuner.current_audio_service = service;
#if DAB_ENABLE_AUDIO
    tuner.audio_service_active = true;
    tuner.audio_codec = DAB_ENABLE_AAC ? TunerHandler::AudioCodec::AAC : TunerHandler::AudioCodec::MP2;
#endif
    tuner.last_recovery = std::chrono::steady_clock::now();
    power_ok = true;
    frequency_ok = true;
}

void wait_for_reads(const unsigned before) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (reads == before && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::yield();
    }
    require(reads > before, "Receiver did not wake");
}

void test_pause_resume_and_shutdown() {
    power_ok = false;
    TunerHandler tuner(100000000 + static_cast<int>(getpid()), nullptr);
    require(!tuner.set_reception_enabled(false), "Uninitialized receiver accepted standby");
    prepare(tuner);
#if DAB_ENABLE_DIAGNOSTICS
    const auto faults = tuner.get_hardware_status().recovery_attempts;
#endif
#if DAB_ENABLE_SCAN
    tuner.scan_active = true;
    require(!tuner.set_reception_enabled(false) && tuner.get_reception_enabled(), "Standby interrupted a scan");
    tuner.scan_active = false;
#endif
#if DAB_ENABLE_AUDIO
    const int reader = open(tuner.get_audio_pipe().c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    require(reader >= 0, "Could not open private audio pipe");
    tuner.audio_pipe->write({1, 2, 3, 4});
#endif
    require(tuner.set_reception_enabled(false), "Could not pause receiver");
#if DAB_ENABLE_AUDIO
    unsigned char stale[4];
    require(read(reader, stale, sizeof(stale)) == 0, "Standby left queued audio or a FIFO writer");
    close(reader);
#endif
    tuner.read_thread = std::thread([&]() {
        tuner.handle();
    });
    for (unsigned repeat = 0; repeat < 20; repeat++) {
        require(tuner.get_state() == "Standby" && !tuner.get_reception_enabled(), "Standby state missing");
        require(tuner.get_frequency() == 197648 && tuner.get_service().id == 54210 && tuner.get_audio_component() == 3, "Standby lost station selection");
#if DAB_ENABLE_AUDIO
        require(tuner.get_audio_codec().empty(), "Standby advertised active audio");
#endif
        require(!tuner.get_signal_status().ofdm_lock, "Standby advertised stale signal");
        const auto before = reads.load();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        require(reads == before, "Standby performed hardware reads");
        require(tuner.set_reception_enabled(false), "Repeated standby failed");
        const auto reset_count = powers.load();
        require(tuner.set_reception_enabled(true), "Could not resume receiver");
        require(powers == reset_count + 1 && opened == 7, "Resume did not restore hardware stream");
        require(tuner.get_service().id == 54210 && tuner.get_audio_component() == 3, "Resume lost secondary component");
#if DAB_ENABLE_AUDIO
        require(tuner.audio_mute.is_muted(), "Resume bypassed fresh-signal mute");
#endif
        require(tuner.set_reception_enabled(true) && powers == reset_count + 1, "Repeated resume reset hardware");
        wait_for_reads(before);
        require(tuner.set_reception_enabled(false), "Could not pause busy receiver");
    }
#if DAB_ENABLE_DIAGNOSTICS
    require(tuner.get_hardware_status().recovery_attempts == faults, "Normal resume counted as a fault");
#endif
    frequency_ok = false;
    require(!tuner.set_reception_enabled(true) && !tuner.get_reception_enabled(), "Failed retune resumed polling");
    require(tuner.get_state() == "Error", "Failed resume was hidden");
    frequency_ok = true;
    require(tuner.set_reception_enabled(true), "Explicit retry after failed resume did not recover");
    require(tuner.set_reception_enabled(false), "Could not pause before shutdown");
    const auto started = std::chrono::steady_clock::now();
    tuner.stop();
    tuner.read_thread.join();
    require(std::chrono::steady_clock::now() - started < std::chrono::seconds(1), "Shutdown hung in standby");
    require(!tuner.set_reception_enabled(true), "Stopped receiver was resurrected");
}

void test_dbus_controls() {
    power_ok = false;
    const int id = 100000001 + static_cast<int>(getpid());
    TunerHandler tuner(id, nullptr);
    prepare(tuner);
    auto connection = sdbus::createSessionBusConnection();
    connection->requestName(sdbus::ServiceName("de.multilan.receptiontest"));
    const DBusHandler handler(id, connection, &tuner);
    connection->enterEventLoopAsync();
    auto client = sdbus::createSessionBusConnection();
    client->setMethodCallTimeout(std::chrono::seconds(2));
    auto proxy = sdbus::createProxy(*client, sdbus::ServiceName("de.multilan.receptiontest"), sdbus::ObjectPath("/de/multilan/dabdaemon/tuner" + std::to_string(id)));
    bool result = false;
    proxy->callMethod("SetReceptionEnabled").onInterface("de.multilan.dabdaemon.Tuner1").withArguments(false).storeResultsTo(result);
    require(result, "D-Bus standby rejected");
    const auto reset_count = powers.load();
    require(!proxy->getProperty("ReceptionEnabled").onInterface("de.multilan.dabdaemon.Tuner1").get<bool>(), "D-Bus enable property is wrong");
    require(proxy->getProperty("State").onInterface("de.multilan.dabdaemon.Tuner1").get<std::string>() == "Standby", "D-Bus state is wrong");
    require(powers == reset_count, "Property read woke receiver");
    proxy->callMethod("CloseService").onInterface("de.multilan.dabdaemon.Tuner1").storeResultsTo(result);
    require(result && tuner.get_reception_enabled() && powers == reset_count + 1, "Normal D-Bus command did not wake receiver");
    require(tuner.get_service().id == 0, "Normal command did not execute after waking");
    require(tuner.set_reception_enabled(false), "Could not pause D-Bus receiver before shutdown");
    tuner.stop();
}
}

extern "C" bool __wrap__ZNK11TunerHelper8power_upEv(TunerHelper *) {
    powers++;
    return power_ok;
}

extern "C" bool __wrap__ZN11TunerHelper13set_frequencyEj(TunerHelper *, uint32_t) {
    return frequency_ok;
}

extern "C" void __wrap__ZN11TunerHelper15open_subchannelEh(TunerHelper *, const uint8_t subchannel) {
    opened = subchannel;
}

extern "C" TunerHelper::SignalStatus __wrap__ZNK11TunerHelper17get_signal_statusEv(TunerHelper *) {
    return {};
}

extern "C" bool __wrap__ZNK11TunerHelper9read_dataEv(TunerHelper *) {
    reads++;
    return true;
}

extern "C" int __wrap_libusb_bulk_transfer(libusb_device_handle *, unsigned char, unsigned char *, int, int *, unsigned int) {
    usb_calls++;
    return LIBUSB_ERROR_IO;
}

int main() {
    char directory[] = "/tmp/dab-reception-test-XXXXXX";
    if (!mkdtemp(directory)) {
        return 1;
    }
    setenv("XDG_CACHE_HOME", directory, 1);
    try {
        test_pause_resume_and_shutdown();
        test_dbus_controls();
        require(usb_calls == 0, "Test attempted physical USB I/O");
        std::filesystem::remove_all(directory);
        std::cout << "RECEPTION_PASS cycles=20 standby_reads=0 selection_preserved=1 failed_resume=1 shutdown=1 dbus=1\n";
        return 0;
    } catch (const std::exception &error) {
        std::filesystem::remove_all(directory);
        std::cerr << error.what() << '\n';
        return 1;
    }
}
