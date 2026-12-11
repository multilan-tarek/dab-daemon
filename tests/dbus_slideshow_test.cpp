#include "../src/handler/dbus_handler.h"
#include "../src/helper/dbus_text.h"

#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <tuple>
#include <unistd.h>

namespace {
using Record = sdbus::Struct<uint16_t, std::string, std::string, bool, bool, int64_t, bool, int64_t, uint8_t, uint8_t, std::string, std::string, std::string, uint8_t, bool>;

void require(const bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}
}

extern "C" int __wrap_libusb_bulk_transfer(libusb_device_handle *, unsigned char, unsigned char *, int, int *, unsigned int) {
    return LIBUSB_ERROR_IO;
}

int main() {
    char directory[] = "/tmp/dab-slideshow-test-XXXXXX";

    if (!mkdtemp(directory)) {
        return 1;
    }

    setenv("XDG_CACHE_HOME", directory, 1);

    try {
        const int id = 100000000 + static_cast<int>(getpid());
        TunerHandler tuner(id, nullptr);
        const std::string bad = "Im Gespr\xFF\xFF\xFF\xC3\xFF\xFF\xFF\xA4"
                                "ch";
        const std::string valid = "Im Gespr\xC3\xA4"
                                  "ch";
        TunerHandler::SlideShowItem item;
        item.transport_id = 42;
        item.content_name = bad;
        item.path = "/tmp/example.jpg";
        item.trigger_time_present = true;
        item.trigger_now = true;
        item.trigger_time = 123456;
        item.expire_time_present = true;
        item.expire_time = 456789;
        item.category_id = 7;
        item.slide_id = 9;
        item.category_title = valid;
        item.click_through_url = "https://example.test/" + bad;
        item.alternative_location_url = std::string("https://example.test/\0", 22);
        item.alert = 1;
        item.active = true;
        tuner.slideshow_items[bad] = item;
        const auto saved = tuner.slideshow_items;
        auto connection = sdbus::createSessionBusConnection();
        connection->requestName(sdbus::ServiceName("de.multilan.slideshowtest"));
        DBusHandler handler(id, connection, &tuner);
        connection->enterEventLoopAsync();
        auto client = sdbus::createSessionBusConnection();
        auto proxy = sdbus::createProxy(*client, sdbus::ServiceName("de.multilan.slideshowtest"), sdbus::ObjectPath("/de/multilan/dabdaemon/tuner" + std::to_string(id)));
        const auto read = [&]() {
            return proxy->getProperty("SlideShowItems").onInterface("de.multilan.dabdaemon.Slideshow1").get<std::vector<Record>>();
        };
        const auto first = read();
        require(first.size() == 1, "Slideshow item disappeared");
        const Record expected{std::tuple{item.transport_id, make_dbus_text(bad), item.path, item.trigger_time_present, item.trigger_now, item.trigger_time, item.expire_time_present, item.expire_time, item.category_id, item.slide_id, valid, make_dbus_text(item.click_through_url), make_dbus_text(item.alternative_location_url), item.alert, item.active}};
        require(first[0] == expected, "Slideshow snapshot fields changed");
        handler.property_change_event({"SlideShowItems"});
        handler.emit_pending_property_changes();
        require(read() == first, "Slideshow emission disconnected its bus owner");
        require(tuner.slideshow_items == saved, "D-Bus export changed raw object identity or metadata");
        std::cout << "DBUS_SLIDESHOW_PASS real_getter=1 real_signal=1 internal_bytes_unchanged=1\n";
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        std::filesystem::remove_all(directory);
        return 1;
    }

    std::filesystem::remove_all(directory);
}
