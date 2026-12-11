#include "dbus_handler.h"
#include "tuner_handler.h"

#include <atomic>
#include <csignal>
#include <iostream>
#include <unistd.h>

namespace {
std::atomic<bool> running = true;
std::atomic<unsigned> usb_transfers = 0;

void stop(const int) {
    running = false;
}
}

extern "C" bool __wrap__ZNK11TunerHelper8power_upEv(TunerHelper *) {
    return false;
}

extern "C" void __wrap__ZN11TunerHelper15open_subchannelEh(TunerHelper *, const uint8_t) {}

extern "C" int __wrap_libusb_bulk_transfer(libusb_device_handle *, const unsigned char, unsigned char *, const int, int *, const unsigned int) {
    usb_transfers++;
    return LIBUSB_ERROR_IO;
}

int main() {
    try {
        std::signal(SIGTERM, stop);
        std::signal(SIGINT, stop);
        const int id = 100000000 + static_cast<int>(getpid());
        TunerHandler tuner(id, nullptr);
        tuner.initialized = true;
        tuner.initialization_failed = false;
        tuner.frequency = 174928;
        tuner.ensemble = "5A";
        tuner.ensemble_label = "Component test";
        tuner.ensemble_short_label = "Test";
        tuner.ensemble_status.ensemble_id = 0xC181;
        tuner.ensemble_status.ecc = 0xE0;
        tuner.signal_status.ofdm_lock = true;
        tuner.signal_status.fec_lock = true;
        tuner.signal_status.fec_sync = true;
        tuner.signal_status.signal_quality_valid = true;
        tuner.signal_status.signal_quality = 80;
        FICDecoder::Service service;
        service.id = 0xD210;
        service.label = "Programme";
        service.short_label = "Radio";
        service.subchannel.id = 1;
        service.subchannel.bitrate = 72;
        service.dab_plus = true;
        tuner.services.emplace(service.id, service);
        tuner.published_services = {service};
        tuner.services_ready = true;

        for (const uint8_t component_id: {0, 7}) {
            FICDecoder::ServiceComponent component;
            component.service_id = service.id;
            component.id = component_id;
            component.subchannel = component_id == 0 ? 1 : 2;
            component.type = 63;
            component.label = component_id == 0 ? "Primary" : "Secondary";
            component.short_label = component.label;
            tuner.service_components.emplace((static_cast<uint64_t>(service.id) << 4) | component_id, component);
            auto subchannel = service.subchannel;
            subchannel.id = component.subchannel;
            subchannel.bitrate = component_id == 0 ? 72 : 96;
            tuner.fic_decoder->subchannels[subchannel.id] = subchannel;
            tuner.fic_decoder->subchannel_components[subchannel.id] = {.defined = true, .type = 63, .subchannel = subchannel.id};
        }

        auto connection = sdbus::createSessionBusConnection(sdbus::ServiceName("de.multilan.dabdaemon"));
        auto manager = sdbus::createObject(*connection, sdbus::ObjectPath("/de/multilan/dabdaemon"));
        manager->addObjectManager();
        DBusHandler handler(id, connection, &tuner);
        handler.emit_interfaces_added_signal();
        std::cout << "READY /de/multilan/dabdaemon/tuner" << id << std::endl;

        while (running) {
            while (connection->processPendingEvent()) {
            }
            handler.emit_pending_property_changes();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }

        return usb_transfers == 0 ? 0 : 2;
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
}
