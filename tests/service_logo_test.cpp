#include "../src/handler/tuner_handler.h"
#include "../src/helper/logo_helper.h"
#include <cstdlib>
#include <filesystem>
#include <future>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <unistd.h>
#include <algorithm>
#include <thread>
#include <array>
#include <cerrno>
#include <fstream>
#include <sys/inotify.h>

namespace {
void require(const bool value, const char *message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

void test_logo_resolution() {
    TunerHandler tuner(100000000 + static_cast<int>(getpid()), nullptr);
    SPIDecoder::ServiceInformation service;
    service.service_id = 42;
    service.multimedia = {{"a.png", "", "image/png", "logo_unrestricted", 128, 128}, {"missing", "/prior", "image/png", "", 0, 0}, {"", "/empty", "image/png", "", 0, 0}};
    tuner.spi_service_information.push_back(service);
    service.data_service = true;
    tuner.spi_service_information.push_back(service);
    service.data_service = false;
    service.multimedia.clear();
    tuner.spi_service_information.push_back(service);
    tuner.spi_assets.emplace(0, TunerHandler::SPIAsset{0, "", "/ignored", "image/png"});
    tuner.spi_assets.emplace(1, TunerHandler::SPIAsset{1, "a.png", "/first", "image/png"});
    tuner.spi_assets.emplace(2, TunerHandler::SPIAsset{2, "a.png", "/second", "image/png"});
    const auto logos = tuner.get_service_logos();
    require(logos.size() == 1, "Data services or empty logo lists were included");
    require(logos[0].service_id == 42 && logos[0].multimedia.size() == 3, "Logo order changed");
    require(logos[0].multimedia[0].path == "/first", "First duplicate asset did not win");
    require(logos[0].multimedia[1].path == "/prior", "Missing asset replaced the previous path");
    require(logos[0].multimedia[2].path == "/empty", "Empty URL matched an asset");
    require(tuner.spi_service_information[0].multimedia[0].path.empty(), "Snapshot mutated source metadata");
}

void test_spi_objects_do_not_block_receiver() {
    TunerHandler tuner(100000002 + static_cast<int>(getpid()), nullptr);
    std::promise<void> entered;
    std::promise<void> release;
    auto gate = release.get_future().share();
    tuner.spi_worker.submit([&] {
        entered.set_value();
        gate.wait();
    });
    entered.get_future().wait();
    MOTDecoder::Object object;
    object.transport_id = 42;
    object.content_type = 0;
    const auto start = std::chrono::steady_clock::now();
    tuner.spi_object_event(object);
    const bool returned_while_busy = std::chrono::steady_clock::now() - start < std::chrono::milliseconds(100);
    const bool deferred = tuner.get_spi_objects().empty();
    release.set_value();
    std::promise<void> drained;
    tuner.spi_worker.submit([&] {
        drained.set_value();
    });
    const bool finished = drained.get_future().wait_for(std::chrono::seconds(2)) == std::future_status::ready;
    require(returned_while_busy && deferred && finished, "SPI object processing blocked the receiver");
    const auto objects = tuner.get_spi_objects();
    require(objects.size() == 1 && objects[0].transport_id == 42, "Deferred SPI object was lost");
    tuner.reset_spi();
    require(tuner.get_spi_objects().empty(), "Retune retained old SPI metadata");
}

void test_large_logo_catalog() {
    TunerHandler tuner(100000001 + static_cast<int>(getpid()), nullptr);
    for (unsigned index = 0; index < 2048; index++) {
        const auto name = std::to_string(index);
        tuner.spi_assets.emplace(index, TunerHandler::SPIAsset{static_cast<uint16_t>(index), name, "/" + name, "image/png"});
    }
    for (unsigned index = 0; index < 256; index++) {
        SPIDecoder::ServiceInformation service;
        service.service_id = index;
        for (unsigned image = 0; image < 8; image++) {
            const auto name = std::to_string(index * 8 + image);
            service.multimedia.push_back({name, "", "image/png", "", 128, 128});
        }
        tuner.spi_service_information.push_back(std::move(service));
    }
    const auto logos = tuner.get_service_logos();
    require(logos.size() == 256, "Large catalog lost services");
    for (unsigned index = 0; index < logos.size(); index++) {
        for (unsigned image = 0; image < 8; image++) {
            require(logos[index].multimedia[image].path == "/" + std::to_string(index * 8 + image), "Large catalog resolved the wrong asset");
        }
    }
}

void test_programme_change_does_not_reread_station_logo() {
    TunerHandler tuner(100000005 + static_cast<int>(getpid()), nullptr);
    tuner.ensemble_status.ecc = 0xE0;
    tuner.ensemble_status.ensemble_id = 0x10BC;
    const auto path = std::filesystem::path(std::getenv("XDG_CACHE_HOME")) / "source.png";
    std::array<uint8_t, 33> png{0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    png[12] = 'I';
    png[13] = 'H';
    png[14] = 'D';
    png[15] = 'R';
    png[19] = 128;
    png[23] = 128;
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<const char *>(png.data()), static_cast<std::streamsize>(png.size()));
    output.close();
    tuner.spi_assets.emplace(1, TunerHandler::SPIAsset{1, "logo.png", path.string(), "image/png"});
    SPIDecoder::ServiceInformation information;
    information.service_id = 42;
    information.multimedia = {{"logo.png", "", "image/png", "logo_colour_square", 128, 128}};
    tuner.spi_update_event({information}, {}, {});
    require(tuner.cached_service_logos.size() == 1, "Initial service information did not cache its logo");
    const int watch = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    require(watch >= 0, "Could not create image access watch");
    if (inotify_add_watch(watch, path.c_str(), IN_OPEN) < 0) {
        close(watch);
        throw std::runtime_error("Could not observe station image access");
    }
    SPIDecoder::Programme programme;
    programme.service_id = 42;
    programme.short_name = "Updated programme";
    tuner.spi_update_event({information}, {programme}, {});
    std::array<char, 4096> events{};
    const bool untouched = read(watch, events.data(), events.size()) < 0 && errno == EAGAIN;
    information.short_name = "Updated station";
    tuner.spi_update_event({information}, {programme}, {});
    const bool reread = read(watch, events.data(), events.size()) > 0;
    close(watch);
    require(untouched, "Programme-only change reread an unchanged station bitmap");
    require(reread, "Station information change no longer refreshes its logo mapping");
    require(tuner.spi_programmes.size() == 1 && tuner.spi_programmes[0].short_name == programme.short_name, "Programme update was lost while avoiding logo work");
}

void test_spi_burst_notifications() {
    TunerHandler tuner(100000004 + static_cast<int>(getpid()), nullptr);
    unsigned notifications = 0;
    tuner.set_property_change_callback([&](const std::vector<std::string> &properties) {
        if (std::find(properties.begin(), properties.end(), "SPIRevision") != properties.end()) {
            notifications++;
        }
    });
    MOTDecoder::Object object;
    for (unsigned index = 0; index < 100; index++) {
        object.transport_id = index;
        tuner.process_spi_object(object);
        tuner.flush_spi_notifications();
    }
    require(notifications < 20, "SPI carousel still emits a full catalog notification for every object");
    require(tuner.get_spi_objects().size() == 100 && tuner.get_spi_revision() == 100, "Coalescing discarded readable SPI updates");
    const auto before = notifications;
    std::this_thread::sleep_for(std::chrono::milliseconds(510));
    tuner.flush_spi_notifications();
    require(notifications == before + 1, "Last SPI burst update was never announced");
}

void test_spi_revision_notification_scope() {
    TunerHandler tuner(100000006 + static_cast<int>(getpid()), nullptr);
    std::vector<std::vector<std::string>> notifications;
    tuner.set_property_change_callback([&](const std::vector<std::string> &properties) {
        notifications.push_back(properties);
    });
    const auto flush = [&] {
        tuner.next_spi_notification = {};
        tuner.flush_spi_notifications();
    };
    const auto full_artwork = [&] {
        require(notifications.size() == 1, "Artwork change was not coalesced into one notification");
        for (const auto &name: {"SPIRevision", "ServiceLogos", "SPIAssets", "Services", "Service"}) {
            require(std::ranges::find(notifications[0], name) != notifications[0].end(), "Artwork notification lost a dependent property");
        }
        notifications.clear();
    };

    SPIDecoder::Programme programme;
    programme.service_id = 42;
    programme.short_name = "New programme";
    tuner.spi_update_event({}, {programme}, {});
    flush();
    require(notifications == std::vector<std::vector<std::string>>{{"SPIRevision"}}, "Programme-only change resent unchanged service and image catalogues");
    notifications.clear();

    MOTDecoder::Object object;
    object.transport_id = 100;
    tuner.process_spi_object(object);
    flush();
    require(notifications == std::vector<std::vector<std::string>>{{"SPIRevision"}}, "MOT status change resent unrelated service or image values");
    notifications.clear();

    // A later metadata-only update must not erase a pending artwork update.
    SPIDecoder::ServiceInformation information;
    information.service_id = 42;
    information.short_name = "Station";
    tuner.spi_update_event({information}, {programme}, {});
    object.transport_id++;
    tuner.process_spi_object(object);
    flush();
    full_artwork();

    programme.short_name = "Next programme";
    tuner.spi_update_event({information}, {programme}, {});
    flush();
    require(notifications == std::vector<std::vector<std::string>>{{"SPIRevision"}}, "An old artwork flag leaked into a later programme update");
    notifications.clear();

    tuner.notify_property_changes({"State", "SPIRevision"});
    full_artwork();

    tuner.process_spi_object_removed(object.transport_id);
    flush();
    require(notifications == std::vector<std::vector<std::string>>{{"SPIRevision"}}, "Removing MOT-only metadata resent an unrelated image catalogue");
}

void test_same_path_spi_image_notification() {
    TunerHandler tuner(100000007 + static_cast<int>(getpid()), nullptr);
    tuner.ensemble_status.ecc = 0xE0;
    tuner.ensemble_status.ensemble_id = 0x10BC;
    SPIDecoder::ServiceInformation information;
    information.service_id = 42;
    information.multimedia = {{"logo.png", "", "image/png", "logo_colour_square", 128, 128}};
    tuner.spi_update_event({information}, {}, {});
    tuner.flush_spi_notifications();
    MOTDecoder::Object image;
    image.transport_id = 1;
    image.content_name = "logo.png";
    image.mime_type = "image/png";
    image.body = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    image.body.resize(33);
    image.body[12] = 'I';
    image.body[13] = 'H';
    image.body[14] = 'D';
    image.body[15] = 'R';
    image.body[19] = 128;
    image.body[23] = 128;
    image.body_size = image.body.size();
    tuner.process_spi_object(image);
    tuner.next_spi_notification = {};
    tuner.flush_spi_notifications();
    require(tuner.cached_service_logos.size() == 1, "Initial SPI image was not cached");
    const auto path = tuner.cached_service_logos[0].path;
    std::vector<std::string> changes;
    tuner.set_property_change_callback([&](const std::vector<std::string> &properties) {
        changes = properties;
    });
    image.body[24] = 8;
    tuner.process_spi_object(image);
    tuner.next_spi_notification = {};
    tuner.flush_spi_notifications();
    require(tuner.cached_service_logos[0].path == path, "Test did not replace an image at the same path");
    const auto bytes = LogoHelper::read_image(path);
    require(bytes == image.body, "Same-path image contents were not replaced");
    for (const auto &name: {"SPIRevision", "SPIAssets", "ServiceLogos", "Service", "Services"}) {
        require(std::ranges::find(changes, name) != changes.end(), "Same-path image update lost a dependent notification");
    }
    changes.clear();
    tuner.process_spi_object_removed(image.transport_id);
    tuner.next_spi_notification = {};
    tuner.flush_spi_notifications();
    require(tuner.get_spi_assets().empty(), "Removed SPI image remains in the readable asset catalogue");
    for (const auto &name: {"SPIRevision", "SPIAssets", "ServiceLogos", "Service", "Services"}) {
        require(std::ranges::find(changes, name) != changes.end(), "Image removal lost a dependent notification");
    }
}

void test_ensemble_progress_coalescing() {
    TunerHandler tuner(100000003 + static_cast<int>(getpid()), nullptr);
    unsigned notifications = 0;
    tuner.set_property_change_callback([&](const std::vector<std::string> &properties) {
        if (std::find(properties.begin(), properties.end(), "EnsembleStatus") != properties.end()) {
            notifications++;
        }
    });
    FICDecoder::EnsembleStatus status;
    status.ensemble_id = 0x10BC;
    status.ecc = 0xE0;
    tuner.ensemble_status_data_event(status);
    require(notifications == 1, "Initial ensemble identity was not announced");
    for (unsigned index = 1; index <= 100; index++) {
        status.cif_counter = index;
        tuner.ensemble_status_data_event(status);
    }
    require(notifications < 20, "CIF progress still emits one D-Bus update per received block");
    require(tuner.get_ensemble_status().cif_counter == 100, "Coalescing froze the readable CIF counter");
    auto before = notifications;
    status.ecc++;
    tuner.ensemble_status_data_event(status);
    require(notifications == before + 1, "Identity change was delayed by CIF coalescing");
    before = notifications;
    status.alarm_active = true;
    tuner.ensemble_status_data_event(status);
    require(notifications == before + 1, "Alarm change was delayed by CIF coalescing");
    before = notifications;
    status.reconfiguration_counter++;
    tuner.ensemble_status_data_event(status);
    require(notifications == before + 1, "Reconfiguration was delayed by CIF coalescing");
    before = notifications;
    std::this_thread::sleep_for(std::chrono::milliseconds(510));
    status.cif_counter++;
    tuner.ensemble_status_data_event(status);
    require(notifications == before + 1, "Continuing CIF progress was never announced");
}
}

extern "C" int __wrap_libusb_bulk_transfer(libusb_device_handle *, unsigned char, unsigned char *, int, int *, unsigned int) {
    return LIBUSB_ERROR_IO;
}

int main() {
    char directory[] = "/tmp/dab-logo-test-XXXXXX";
    if (!mkdtemp(directory)) {
        return 1;
    }
    setenv("XDG_CACHE_HOME", directory, 1);
    try {
        test_logo_resolution();
        test_large_logo_catalog();
        test_spi_objects_do_not_block_receiver();
        test_ensemble_progress_coalescing();
        test_spi_burst_notifications();
        test_programme_change_does_not_reread_station_logo();
        test_spi_revision_notification_scope();
        test_same_path_spi_image_notification();
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        std::filesystem::remove_all(directory);
        return 1;
    }
    std::filesystem::remove_all(directory);
    std::cout << "Service logo resolution passed\n";
}
