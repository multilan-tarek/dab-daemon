#include "tuner_handler.h"
#include <array>
#include <cerrno>
#include <fcntl.h>
#include <iostream>
#include <stdexcept>
#include <unistd.h>

namespace {
TunerHandler *active_tuner = nullptr;
TunerHelper::SignalStatus hardware_signal;
unsigned signal_reads = 0;
unsigned usb_transfers = 0;
bool tune_success = true;
uint8_t opened_subchannel = 0xFF;

void require(const bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

class AudioReader {
public:
    explicit AudioReader(const TunerHandler &tuner)
        : descriptor(open(tuner.get_audio_pipe().c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC)) {
        require(descriptor >= 0, "Could not open the isolated audio pipe");
    }

    ~AudioReader() {
        ::close(descriptor);
    }

    std::vector<uint8_t> read() const {
        std::array<uint8_t, 4096> buffer{};
        const auto received = ::read(descriptor, buffer.data(), buffer.size());
        require(received >= 0 || errno == EAGAIN, "Audio pipe read failed");
        return received > 0 ? std::vector<uint8_t>(buffer.begin(), buffer.begin() + received) : std::vector<uint8_t>{};
    }

    bool connected() const {
        uint8_t byte = 0;
        return ::read(descriptor, &byte, 1) < 0 && errno == EAGAIN;
    }

private:
    int descriptor = -1;
};

void receive_good_signal(AudioMute &mute, const AudioMute::Clock::time_point now) {
    for (unsigned index = 0; index <= 3; index++) {
        mute.update(true, true, 100, now - std::chrono::milliseconds(300 - index * 100));
    }
}

void prepare(TunerHandler &tuner) {
    active_tuner = &tuner;
    tuner.initialized = true;
    tuner.initialization_failed = false;
    tuner.frequency = 174928;
    tuner.audio_service_active = true;
#if DAB_ENABLE_AAC
    tuner.audio_codec = TunerHandler::AudioCodec::AAC;
#else
    tuner.audio_codec = TunerHandler::AudioCodec::MP2;
#endif
    tune_success = true;
    signal_reads = 0;
    receive_good_signal(tuner.audio_mute, AudioMute::Clock::now());
}

void emit_audio(const TunerHandler &tuner) {
#if DAB_ENABLE_AAC
    tuner.access_unit_event({.data = {0x21, 0x10, 0x56}, .sampling_rate = 32000, .channels = 2});
#else
    tuner.mp2_frame_event({.data = {0xFF, 0xFC, 0x84, 0xC0}});
#endif
}

void test_signal_thresholds_and_stable_recovery() {
    AudioMute mute;
    const auto start = AudioMute::Clock::now();
    require(mute.is_muted(), "Audio was not muted at startup");
    mute.update(true, true, 100, start);
    mute.update(true, true, 100, start + std::chrono::milliseconds(100));
    mute.update(true, true, 100, start + std::chrono::milliseconds(200));
    require(mute.is_muted(), "Audio resumed before reception was stable");
    mute.update(true, true, 100, start + std::chrono::milliseconds(300));
    require(!mute.is_muted(), "Stable reception did not restore audio");
    mute.update(true, true, 800, start + std::chrono::milliseconds(400));
    require(!mute.is_muted(), "Moderate deterioration caused mute chatter");
    mute.update(true, true, 810, start + std::chrono::milliseconds(500));
    require(mute.is_muted(), "Very poor raw CER did not mute immediately");
    mute.update(true, true, 750, start + std::chrono::milliseconds(600));
    mute.update(true, true, 750, start + std::chrono::milliseconds(700));
    require(mute.is_muted(), "Audio resumed inside the hysteresis band");
    receive_good_signal(mute, start + std::chrono::seconds(1));
    require(!mute.is_muted(), "Good reception did not restore audio after a dropout");
    mute.update(false, true, 0, start + std::chrono::milliseconds(1100));
    require(mute.is_muted(), "Lost synchronization did not mute immediately");
    receive_good_signal(mute, start + std::chrono::milliseconds(1500));
    mute.update(true, false, 0, start + std::chrono::milliseconds(1600));
    require(mute.is_muted(), "Missing quality data allowed audio through");
}

void test_interrupted_recovery_and_stale_samples() {
    AudioMute mute;
    const auto start = AudioMute::Clock::now();
    mute.update(true, true, 100, start);
    mute.update(true, true, 100, start + std::chrono::milliseconds(100));
    mute.update(true, true, 750, start + std::chrono::milliseconds(200));
    mute.update(true, true, 100, start + std::chrono::milliseconds(300));
    mute.update(true, true, 100, start + std::chrono::milliseconds(400));
    require(mute.is_muted(), "Interrupted acquisition reused an older recovery period");
    mute.update(true, true, 100, start + std::chrono::milliseconds(500));
    mute.update(true, true, 100, start + std::chrono::milliseconds(600));
    require(!mute.is_muted(), "Continuous recovery failed");
    mute.update(true, true, 100, start + std::chrono::seconds(2));
    require(mute.is_muted(), "A long signal polling gap retained an old unmute decision");
    mute.update(true, true, 100, start + std::chrono::milliseconds(2100));
    mute.reset();
    mute.update(true, true, 100, start + std::chrono::milliseconds(2200));
    require(mute.is_muted(), "Service change reused previous acquisition state");
}

void test_fifo_output_and_codec_gates() {
    TunerHandler tuner(100000000 + static_cast<int>(getpid()), nullptr);
    prepare(tuner);
    const AudioReader reader(tuner);
    emit_audio(tuner);
    require(!reader.read().empty(), "Healthy selected audio did not reach the FIFO");
    tuner.audio_mute.reset();
    emit_audio(tuner);
    require(reader.read().empty() && reader.connected(), "Mute wrote audio or disconnected the player");
    receive_good_signal(tuner.audio_mute, AudioMute::Clock::now());
    emit_audio(tuner);
    require(!reader.read().empty(), "Audio did not resume on the existing FIFO");
    tuner.audio_service_active = false;
    emit_audio(tuner);
    require(reader.read().empty(), "An inactive service wrote audio");
#if DAB_ENABLE_AAC && DAB_ENABLE_MP2
    tuner.audio_service_active = true;
    tuner.audio_codec = TunerHandler::AudioCodec::MP2;
    tuner.access_unit_event({.data = {0x21, 0x10}, .sampling_rate = 32000, .channels = 2});
    require(reader.read().empty(), "An old AAC callback leaked into an MP2 stream");
    tuner.mp2_frame_event({.data = {0xFF, 0xFC, 0x84, 0xC0}});
    require(reader.read() == std::vector<uint8_t>({0xFF, 0xFC, 0x84, 0xC0}), "MP2 output changed while unmuted");
    tuner.audio_mute.reset();
    tuner.mp2_frame_event({.data = {0xFF, 0xFC, 0x84, 0xC0}});
    require(reader.read().empty(), "Muted MP2 frames reached the FIFO");
#endif
}

void test_service_and_frequency_changes_start_muted() {
    TunerHandler tuner(100000000 + static_cast<int>(getpid()), nullptr);
    prepare(tuner);
    const AudioReader reader(tuner);
    FICDecoder::Service service;
    service.id = 0xD210;
    service.subchannel.id = 1;
    service.subchannel.bitrate = 72;
#if DAB_ENABLE_AAC
    service.dab_plus = true;
#endif
    tuner.services.emplace(service.id, service);
    require(!tuner.set_service(0xFFFF), "Unknown service was accepted");
    require(!tuner.audio_mute.is_muted(), "Rejected selection interrupted the current service");
    emit_audio(tuner);
    require(tuner.set_service(service.id), "Mocked service selection failed");
    require(tuner.audio_mute.is_muted(), "Service selection did not wait for fresh reception");
    require(reader.read().empty() && reader.connected(), "Service selection retained buffered audio from the old station");
    receive_good_signal(tuner.audio_mute, AudioMute::Clock::now());
    emit_audio(tuner);
    require(!reader.read().empty(), "New service did not resume on the existing FIFO");
    emit_audio(tuner);
    require(tuner.set_frequency(176640), "Mocked frequency change failed");
    require(tuner.audio_mute.is_muted(), "Frequency change reused the previous signal state");
    require(reader.read().empty() && reader.connected(), "Frequency change retained buffered audio from the old station");
    receive_good_signal(tuner.audio_mute, AudioMute::Clock::now());
    tune_success = false;
    require(!tuner.set_frequency(178352), "Failed frequency change reported success");
    require(tuner.audio_mute.is_muted(), "A failed hardware transition left audio open");
}

void test_audio_component_selection_and_removal() {
    TunerHandler tuner(100000000 + static_cast<int>(getpid()), nullptr);
    prepare(tuner);
    FICDecoder::Service service;
    service.id = 0xD210;
    service.label = "Programme";
    service.subchannel.id = 1;
    service.subchannel.bitrate = 72;
#if DAB_ENABLE_AAC
    service.dab_plus = true;
#endif
    tuner.services.emplace(service.id, service);
    FICDecoder::ServiceComponent primary;
    primary.service_id = service.id;
    primary.id = 0;
    primary.subchannel = 1;
    primary.type = service.dab_plus ? 63 : 0;
    tuner.service_components.emplace(static_cast<uint64_t>(service.id) << 4, primary);
    auto secondary = primary;
    secondary.id = 7;
    secondary.subchannel = 2;
    const auto secondary_key = (static_cast<uint64_t>(service.id) << 4) | 7;
    tuner.service_components.emplace(secondary_key, secondary);
    tuner.fic_decoder->subchannels[2] = {.id = 2, .bitrate = 96};
    tuner.fic_decoder->subchannel_components[2] = {.defined = true, .type = secondary.type, .subchannel = 2};

    require(tuner.set_service(service.id), "Primary programme selection failed");
    require(tuner.get_audio_component() == 0 && opened_subchannel == 1, "Primary SCIdS zero was not selected");
    receive_good_signal(tuner.audio_mute, AudioMute::Clock::now());
    require(!tuner.set_audio_component(service.id, 16), "An invalid SCIdS was accepted");
    require(!tuner.set_audio_component(service.id, 3), "An unknown component was accepted");
    require(!tuner.audio_mute.is_muted(), "Rejected component selection muted the current programme");
    require(tuner.set_audio_component(service.id, 7), "Secondary component selection failed");
    require(tuner.get_audio_component() == 7 && opened_subchannel == 2, "The secondary hardware subchannel was not selected");
    require(tuner.get_service().id == service.id && tuner.get_service().subchannel.id == 2 && tuner.get_service().subchannel.bitrate == 96, "Service does not describe the active audio subchannel");
    require(tuner.services.at(service.id).subchannel.id == 1, "Component selection changed the primary station catalogue");
    require(tuner.audio_mute.is_muted(), "Component selection did not mute old audio");
    receive_good_signal(tuner.audio_mute, AudioMute::Clock::now());
    tuner.service_components.at(secondary_key).conditional_access = true;
    require(!tuner.set_audio_component(service.id, 7), "Encrypted audio component was accepted");
    require(!tuner.audio_mute.is_muted() && tuner.get_audio_component() == 7, "Rejected encrypted component changed active playback");
    tuner.service_components.at(secondary_key).conditional_access = false;
#if !DAB_ENABLE_AAC || !DAB_ENABLE_MP2
    const uint8_t unavailable_type = DAB_ENABLE_AAC ? 0 : 63;
    tuner.service_components.at(secondary_key).type = unavailable_type;
    tuner.fic_decoder->subchannel_components.at(2).type = unavailable_type;
    require(!tuner.set_audio_component(service.id, 7), "A compiled-out audio codec was accepted");
    require(!tuner.audio_mute.is_muted() && tuner.get_audio_component() == 7, "Unavailable codec changed active playback");
    tuner.service_components.at(secondary_key).type = secondary.type;
    tuner.fic_decoder->subchannel_components.at(2).type = secondary.type;
#endif
    tuner.fic_decoder->subchannel_components.at(2).defined = false;
    require(!tuner.set_audio_component(service.id, 7), "Incomplete transport information was accepted");
    tuner.fic_decoder->subchannel_components.at(2).defined = true;
    require(tuner.set_service(service.id) && opened_subchannel == 1 && tuner.get_audio_component() == 0, "SetService did not return to the primary component");
    require(tuner.set_audio_component(service.id, 7), "Could not select the secondary component before its removal");
    auto changed = secondary;
    changed.subchannel = 3;
    tuner.service_component_data_event(changed);
    require(tuner.get_audio_component() == 0xFF && tuner.get_service().id == 0 && tuner.audio_mute.is_muted(), "Reconfigured component retained the previous audio channel");
    tuner.service_component_data_event(secondary);
    require(tuner.set_audio_component(service.id, 7), "Could not select the component after reconfiguration");
    tuner.service_component_removed_event(secondary_key);
    require(tuner.get_audio_component() == 0xFF && tuner.get_service().id == 0 && tuner.audio_mute.is_muted(), "Removed component remained selected or audible");
}

void test_signal_is_checked_before_audio() {
    TunerHandler tuner(100000000 + static_cast<int>(getpid()), nullptr);
    prepare(tuner);
    const AudioReader reader(tuner);
    emit_audio(tuner);
    require(!reader.read().empty(), "Initial audio was not delivered");
    hardware_signal = {};
    hardware_signal.ofdm_lock = true;
    hardware_signal.fec_lock = true;
    hardware_signal.fec_sync = true;
    hardware_signal.msc_cer_valid = true;
    hardware_signal.msc_cer = 900;
    tuner.running = true;
    tuner.handle();
    require(signal_reads == 1, "Audio loop did not poll reception quality");
    require(reader.read().empty() && reader.connected(), "Bad reception leaked a frame before mute");
}
}

extern "C" bool __wrap__ZNK11TunerHelper8power_upEv(TunerHelper *) {
    return false;
}

extern "C" bool __wrap__ZN11TunerHelper13set_frequencyEj(TunerHelper *, const uint32_t) {
    require(active_tuner->audio_mute.is_muted(), "Hardware retune started before mute");
    return tune_success;
}

extern "C" void __wrap__ZN11TunerHelper15open_subchannelEh(TunerHelper *, const uint8_t subchannel) {
    opened_subchannel = subchannel;
    require(active_tuner->audio_mute.is_muted(), "Hardware service switch started before mute");
}

extern "C" TunerHelper::SignalStatus __wrap__ZNK11TunerHelper17get_signal_statusEv(TunerHelper *) {
    signal_reads++;
    return hardware_signal;
}

extern "C" bool __wrap__ZNK11TunerHelper9read_dataEv(TunerHelper *) {
    require(signal_reads > 0, "Audio was processed before the current signal status");
    emit_audio(*active_tuner);
    active_tuner->running = false;
    return true;
}

extern "C" int __wrap_libusb_bulk_transfer(libusb_device_handle *, const unsigned char, unsigned char *, const int, int *, const unsigned int) {
    usb_transfers++;
    return LIBUSB_ERROR_IO;
}

int main() {
    try {
        test_signal_thresholds_and_stable_recovery();
        test_interrupted_recovery_and_stale_samples();
        test_fifo_output_and_codec_gates();
        test_service_and_frequency_changes_start_muted();
        test_audio_component_selection_and_removal();
        test_signal_is_checked_before_audio();
        require(usb_transfers == 0, "A test attempted an unexpected USB transfer");
        std::cout << "Audio mute tests passed" << std::endl;
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
}
