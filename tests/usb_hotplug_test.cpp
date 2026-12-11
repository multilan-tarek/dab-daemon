#include "main_handler.h"
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
struct MockDevice {
    uint8_t address;
    uint16_t vendor_id = 0x16C0;
};

MockDevice first_device{7};
MockDevice second_device{8};
MockDevice *connected_device = &first_device;
libusb_hotplug_callback_fn hotplug_callback = nullptr;
void *hotplug_user_data = nullptr;
thread_local bool inside_callback = false;
std::vector<std::pair<MockDevice *, libusb_hotplug_event>> pending_events;
int claim_result = LIBUSB_SUCCESS;
int close_count = 0;
bool timeout_bounded = false;
bool callback_deregistered = false;
bool initialization_success = true;
int initialization_count = 0;
int open_count = 0;

void require(const bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void emit_hotplug(MockDevice &device, const libusb_hotplug_event event) {
    if (event == LIBUSB_HOTPLUG_EVENT_DEVICE_ARRIVED) {
        connected_device = &device;
    } else if (connected_device == &device) {
        connected_device = nullptr;
    }

    inside_callback = true;
    hotplug_callback(nullptr, reinterpret_cast<libusb_device *>(&device), event, hotplug_user_data);
    inside_callback = false;
}

void test_hotplug_dispatch() {
    const auto main_thread = std::this_thread::get_id();
    std::vector<std::pair<uint8_t, bool>> received;

    {
        USBHandler handler([&](const USBHandler::Device device) {
            require(!inside_callback, "Tuner initialization ran inside a libusb hotplug callback");
            require(std::this_thread::get_id() == main_thread, "Tuner initialization ran on the USB read thread");
            received.emplace_back(device.address, true);
        },
            [&](const USBHandler::Device device) {
                require(!inside_callback, "Tuner teardown ran inside a libusb hotplug callback");
                require(std::this_thread::get_id() == main_thread, "Tuner teardown ran on the USB read thread");
                received.emplace_back(device.address, false);
            });

        handler.init();
        require(received.empty(), "Startup enumeration was dispatched before leaving the hotplug callback");
        handler.handle();
        require(received == std::vector<std::pair<uint8_t, bool>>{{7, true}}, "An already connected tuner was not discovered");
        require(timeout_bounded, "USB event handling can block registration retries indefinitely");

        pending_events = {{&first_device, LIBUSB_HOTPLUG_EVENT_DEVICE_LEFT}, {&second_device, LIBUSB_HOTPLUG_EVENT_DEVICE_ARRIVED}};
        handler.handle();
        require(received == std::vector<std::pair<uint8_t, bool>>{{7, true}, {7, false}, {8, true}}, "Replug events or the new USB address were lost");

        std::thread read_thread([]() {
            emit_hotplug(second_device, LIBUSB_HOTPLUG_EVENT_DEVICE_LEFT);
        });
        read_thread.join();
        require(received.size() == 3, "A read-thread callback attempted to tear down its own tuner");
        handler.handle();
        require(received.back() == std::pair<uint8_t, bool>{8, false}, "A disconnect reported by the read thread was lost");

        const USBHandler::Device device{0x16C0, 0x05DC, 1, 7};
        connected_device = &first_device;
        claim_result = LIBUSB_ERROR_BUSY;
        require(handler.get_device_handle(device) == nullptr && close_count == 1, "A failed interface claim leaked a device handle");
        claim_result = LIBUSB_SUCCESS;
        auto *handle = handler.get_device_handle(device);
        require(handle != nullptr, "Opening a temporarily busy device did not recover");
        libusb_close(handle);

        first_device.vendor_id = 0x1234;
        const auto previous_opens = open_count;
        require(handler.get_device_handle(device) == nullptr && open_count == previous_opens, "A different device reusing the USB address was opened as a tuner");
        first_device.vendor_id = 0x16C0;
    }

    require(callback_deregistered, "USB hotplug callback was not deregistered");
}

std::vector<sdbus::ObjectPath> get_tuners(sdbus::IProxy &manager) {
    sdbus::Variant result;
    manager.callMethod("Get").onInterface("org.freedesktop.DBus.Properties").withArguments(std::string("de.multilan.dabdaemon.Manager1"), std::string("Tuners")).storeResultsTo(result);
    return result.get<std::vector<sdbus::ObjectPath>>();
}

void wait_for_retry(MainHandler &handler) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1050));
    handler.handle();
}

void test_tuner_registration() {
    initialization_count = 0;
    claim_result = LIBUSB_ERROR_BUSY;
    MainHandler handler;
    auto connection = sdbus::createSessionBusConnection();
    auto manager = sdbus::createProxy(*connection, sdbus::ServiceName("de.multilan.dabdaemon"), sdbus::ObjectPath("/de/multilan/dabdaemon"));
    handler.handle();
    require(get_tuners(*manager).empty(), "A busy USB device was exposed as a usable tuner");
    claim_result = LIBUSB_SUCCESS;
    wait_for_retry(handler);
    const auto initial_tuners = get_tuners(*manager);
    require(initial_tuners.size() == 1 && initialization_count == 1, "A temporarily busy device was never registered without another hotplug event");

    pending_events = {{&first_device, LIBUSB_HOTPLUG_EVENT_DEVICE_LEFT}};
    handler.handle();
    require(get_tuners(*manager).empty(), "A disconnected tuner remained in the manager list");

    initialization_success = false;
    pending_events = {{&second_device, LIBUSB_HOTPLUG_EVENT_DEVICE_ARRIVED}};
    handler.handle();
    require(get_tuners(*manager).empty(), "Failed tuner initialization was registered on D-Bus");
    initialization_success = true;
    wait_for_retry(handler);
    require(get_tuners(*manager) == initial_tuners && initialization_count == 3, "Replug with a new USB address did not recover after an initialization failure");

    pending_events = {{&second_device, LIBUSB_HOTPLUG_EVENT_DEVICE_ARRIVED}};
    handler.handle();
    require(get_tuners(*manager).size() == 1 && initialization_count == 3, "A duplicate arrival registered the tuner twice");

    pending_events = {{&second_device, LIBUSB_HOTPLUG_EVENT_DEVICE_LEFT}};
    handler.handle();
    claim_result = LIBUSB_ERROR_ACCESS;
    pending_events = {{&first_device, LIBUSB_HOTPLUG_EVENT_DEVICE_ARRIVED}};
    handler.handle();
    pending_events = {{&first_device, LIBUSB_HOTPLUG_EVENT_DEVICE_LEFT}};
    handler.handle();
    const auto previous_opens = open_count;
    wait_for_retry(handler);
    require(get_tuners(*manager).empty() && open_count == previous_opens, "Registration was retried after the device was disconnected");
}
}

// Keep hardware initialization minimal while exercising the real USB and manager lifecycle.
TunerHandler::TunerHandler(const int id, libusb_device_handle *device_handle, const RuntimeOptions &options)
    : ensemble_cache(id, options.cache_directory),
      receiver_priority(options.receiver_priority < 0 ? 0 : options.receiver_priority) {
    require(!inside_callback, "Hardware initialization is still called inside a hotplug callback");
    this->device_handle = device_handle;
    initialized = initialization_success;
    initialization_count++;
}

TunerHandler::~TunerHandler() {
    libusb_close(device_handle);
}

bool TunerHandler::is_ready() const {
    return initialized;
}

DBusHandler::DBusHandler(const int id, const std::unique_ptr<sdbus::IConnection> &connection, TunerHandler *) {
    object = sdbus::createObject(*connection, sdbus::ObjectPath("/de/multilan/dabdaemon/tuner" + std::to_string(id)));
    // clang-format off: preserve the D-Bus vtable layout.
    object->addVTable(sdbus::registerProperty("State").withGetter([]() {
        return std::string("Idle");
    })).forInterface("de.multilan.dabdaemon.Tuner1");
    // clang-format on
}

DBusHandler::~DBusHandler() = default;

void DBusHandler::emit_interfaces_added_signal() {
    object->emitInterfacesAddedSignal();
}

void DBusHandler::emit_interfaces_removed_signal() {
    object->emitInterfacesRemovedSignal();
}

void DBusHandler::emit_pending_property_changes() {
}

extern "C" int libusb_init(libusb_context **context) {
    *context = reinterpret_cast<libusb_context *>(&first_device);
    return LIBUSB_SUCCESS;
}

extern "C" void libusb_exit(libusb_context *) {
}

extern "C" int libusb_has_capability(uint32_t) {
    return 1;
}

extern "C" int libusb_hotplug_register_callback(libusb_context *, int, const int flags, int, int, int, const libusb_hotplug_callback_fn callback, void *user_data, libusb_hotplug_callback_handle *handle) {
    hotplug_callback = callback;
    hotplug_user_data = user_data;
    *handle = 1;

    if ((flags & LIBUSB_HOTPLUG_ENUMERATE) && connected_device) {
        emit_hotplug(first_device, LIBUSB_HOTPLUG_EVENT_DEVICE_ARRIVED);
    }

    return LIBUSB_SUCCESS;
}

extern "C" void libusb_hotplug_deregister_callback(libusb_context *, libusb_hotplug_callback_handle) {
    callback_deregistered = true;
}

extern "C" int libusb_handle_events_timeout_completed(libusb_context *, timeval *timeout, int *) {
    timeout_bounded = timeout && timeout->tv_sec == 0 && timeout->tv_usec > 0 && timeout->tv_usec <= 100000;
    const auto events = std::move(pending_events);
    pending_events.clear();

    for (const auto &[device, event]: events) {
        emit_hotplug(*device, event);
    }

    return LIBUSB_SUCCESS;
}

extern "C" int libusb_get_device_descriptor(libusb_device *device, libusb_device_descriptor *descriptor) {
    descriptor->idVendor = reinterpret_cast<MockDevice *>(device)->vendor_id;
    descriptor->idProduct = 0x05DC;
    return LIBUSB_SUCCESS;
}

extern "C" uint8_t libusb_get_device_address(libusb_device *device) {
    return reinterpret_cast<MockDevice *>(device)->address;
}

extern "C" uint8_t libusb_get_bus_number(libusb_device *) {
    return 1;
}

extern "C" ssize_t libusb_get_device_list(libusb_context *, libusb_device ***list) {
    *list = static_cast<libusb_device **>(std::calloc(2, sizeof(libusb_device *)));
    (*list)[0] = reinterpret_cast<libusb_device *>(connected_device);
    return connected_device ? 1 : 0;
}

extern "C" void libusb_free_device_list(libusb_device **list, int) {
    std::free(list);
}

extern "C" int libusb_open(libusb_device *device, libusb_device_handle **handle) {
    open_count++;
    *handle = reinterpret_cast<libusb_device_handle *>(device);
    return LIBUSB_SUCCESS;
}

extern "C" int libusb_set_auto_detach_kernel_driver(libusb_device_handle *, int) {
    return LIBUSB_SUCCESS;
}

extern "C" int libusb_claim_interface(libusb_device_handle *, int) {
    return claim_result;
}

extern "C" void libusb_close(libusb_device_handle *) {
    close_count++;
}

int main() {
    try {
        test_hotplug_dispatch();
        test_tuner_registration();
        std::cout << "USB hotplug dispatch and tuner registration tests passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
