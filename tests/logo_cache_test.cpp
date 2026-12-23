#include "logo_cache.h"
#include "logo_helper.h"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <zlib.h>

namespace {
void require(const bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void append_integer(std::vector<uint8_t> &data, const uint32_t value) {
    for (int shift = 24; shift >= 0; shift -= 8) {
        data.push_back(static_cast<uint8_t>(value >> shift));
    }
}

void append_chunk(std::vector<uint8_t> &png, const std::string &type, const std::vector<uint8_t> &data) {
    append_integer(png, static_cast<uint32_t>(data.size()));
    const size_t offset = png.size();
    png.insert(png.end(), type.begin(), type.end());
    png.insert(png.end(), data.begin(), data.end());
    append_integer(png, crc32(0, png.data() + offset, static_cast<uInt>(png.size() - offset)));
}

void write_png(const std::filesystem::path &path, const uint32_t width, const uint32_t height, const uint8_t colour, const size_t padding = 0) {
    std::vector<uint8_t> header;
    append_integer(header, width);
    append_integer(header, height);
    header.insert(header.end(), {8, 2, 0, 0, 0});
    std::vector<uint8_t> pixels((width * 3 + 1) * height, colour);

    for (uint32_t row = 0; row < height; row++) {
        pixels[row * (width * 3 + 1)] = 0;
    }

    uLongf length = compressBound(pixels.size());
    std::vector<uint8_t> compressed(length);
    require(compress2(compressed.data(), &length, pixels.data(), pixels.size(), Z_BEST_SPEED) == Z_OK, "Could not generate PNG fixture");
    compressed.resize(length);
    std::vector<uint8_t> png{0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    append_chunk(png, "IHDR", header);
    append_chunk(png, "IDAT", compressed);

    if (padding != 0) {
        append_chunk(png, "paDd", std::vector<uint8_t>(padding, 0));
    }

    append_chunk(png, "IEND", {});
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<const char *>(png.data()), static_cast<std::streamsize>(png.size()));
}

void test_persistence(const std::filesystem::path &directory) {
    const auto source = directory / "source.png";
    const auto cache_directory = directory / "cache";
    write_png(source, 128, 128, 32);
    std::string cached_path;

    {
        const LogoCache cache(0, cache_directory.string());
        const auto cached = cache.store(0xD210, 0xE0, 0x10BC, source.string());
        require(cached && cached->size == 128 && cached->mime_type == "image/png", "A square station logo was not cached");
        cached_path = cached->path;
        require(cached_path != source && std::filesystem::is_regular_file(cached_path), "The cached logo still depends on a temporary SPI file");
    }

    std::filesystem::remove(source);
    const LogoCache restored(1, cache_directory.string());
    auto logos = restored.load(0xE0, 0x10BC);
    require(logos.size() == 1 && logos[0].service_id == 0xD210 && logos[0].path == cached_path, "Station logo did not survive daemon/tuner recreation");
    require(restored.load(0xE1, 0x10BC).empty() && restored.load(0xE0, 0x10BD).empty(), "A logo from another country or ensemble was reused");
    require(restored.load(0, 0x10BC).empty() && !restored.store(0xD210, 0, 0x10BC, cached_path), "Unknown ensemble identity was accepted");

    write_png(source, 32, 32, 64);
    const auto smaller = restored.store(0xD210, 0xE0, 0x10BC, source.string());
    require(smaller && smaller->size == 128, "A smaller carousel logo replaced the best available square logo");
    write_png(source, 128, 128, 128);
    const auto old_data = LogoHelper::read_image(cached_path);
    require(restored.store(0xD210, 0xE0, 0x10BC, source.string()).has_value(), "An updated station logo was rejected");
    require(LogoHelper::read_image(cached_path) != old_data, "New broadcast pixels did not replace the cached logo");
    const auto modified = std::filesystem::last_write_time(cached_path);
    restored.store(0xD210, 0xE0, 0x10BC, source.string());
    require(std::filesystem::last_write_time(cached_path) == modified, "Identical carousel repetitions rewrote the cache");

    write_png(source, 320, 240, 0);
    require(!restored.store(0xD210, 0xE0, 0x10BC, source.string()), "A rectangular programme image was cached as a station logo");
    write_png(source, 1, 1, 0);
    std::filesystem::resize_file(source, LogoHelper::MAX_BYTES + 1);
    require(!restored.store(0xD210, 0xE0, 0x10BC, source.string()), "An oversized image was cached");

    std::filesystem::last_write_time(cached_path, std::filesystem::file_time_type::clock::now() - std::chrono::hours(24 * 31));
    require(restored.load(0xE0, 0x10BC).empty() && !std::filesystem::exists(cached_path), "Expired logo cache entries were retained");

    write_png(source, 1, 1, 0);

    for (uint32_t service_id = 1; service_id <= 257; service_id++) {
        restored.store(service_id, 0xE0, 0x10BC, source.string());
    }

    require(restored.load(0xE0, 0x10BC).size() == 256, "Logo cache entry limit was not enforced");
    std::filesystem::create_symlink(source, cache_directory / "E0-10BC" / "FFFFFFFF.png");
    require(restored.load(0xE0, 0x10BC).size() == 256, "A symlink was followed when loading cached logos");

    write_png(source, 1, 1, 0, 1024 * 1024);

    for (uint32_t service_id = 1000; service_id < 1033; service_id++) {
        restored.store(service_id, 0xE0, 0x10BC, source.string());
    }

    uintmax_t total = 0;

    for (const auto &logo: restored.load(0xE0, 0x10BC)) {
        total += std::filesystem::file_size(logo.path);
    }

    require(total <= 32 * 1024 * 1024, "Logo cache byte limit was not enforced");
}

uintmax_t cached_bytes(const std::filesystem::path &directory) {
    uintmax_t total = 0;
    if (!std::filesystem::exists(directory)) {
        return total;
    }
    for (const auto &entry: std::filesystem::recursive_directory_iterator(directory)) {
        if (entry.is_regular_file()) {
            total += entry.file_size();
        }
    }
    return total;
}

void test_configured_limit(const std::filesystem::path &directory) {
    const auto source = directory / "limited-source.png";
    const auto cache_directory = directory / "limited-cache";
    write_png(source, 1, 1, 0);
    const auto bytes = std::filesystem::file_size(source);
    {
        const LogoCache cache(0, cache_directory.string(), bytes * 3);
        const auto first = cache.store(1, 0xE0, 0x10BC, source.string());
        const auto second = cache.store(2, 0xE0, 0x10BC, source.string());
        const auto third = cache.store(3, 0xE0, 0x10BC, source.string());
        require(first && second && third, "Configured cache rejected images within its limit");
        const auto now = std::filesystem::file_time_type::clock::now();
        std::filesystem::last_write_time(first->path, now - std::chrono::hours(48));
        std::filesystem::last_write_time(second->path, now - std::chrono::hours(24));
        const auto fourth = cache.store(4, 0xE0, 0x10BC, source.string());
        require(fourth && std::filesystem::exists(fourth->path), "Newly cached logo was immediately evicted");
        require(!std::filesystem::exists(first->path) && std::filesystem::exists(second->path), "Cache did not evict the oldest logo first");
        require(cached_bytes(cache_directory) <= bytes * 3, "Configured byte limit was exceeded");
    }
    const auto temporary = cache_directory / "E0-10BC/00000005.png.tmp";
    std::filesystem::copy_file(source, temporary);
    {
        const LogoCache smaller(0, cache_directory.string(), bytes * 2);
        smaller.cleanup();
        require(!std::filesystem::exists(temporary), "Abandoned temporary image was not cleaned on startup");
        require(cached_bytes(cache_directory) <= bytes * 2, "Reduced limit was not enforced on startup");
        require(smaller.load(0xE0, 0x10BC).size() == 2, "Persistent logos were lost on cache recreation");
    }
    {
        const LogoCache disabled(0, cache_directory.string(), 0);
        require(disabled.load(0xE0, 0x10BC).empty() && cached_bytes(cache_directory) == 0, "Zero budget retained cached logo bytes");
        require(std::filesystem::is_empty(cache_directory), "Empty ensemble directories accumulated after cleanup");
        require(!disabled.store(5, 0xE0, 0x10BC, source.string()), "Zero budget still cached logos");
    }
    const auto undersized = directory / "undersized-cache";
    const LogoCache small(0, undersized.string(), bytes - 1);
    require(!small.store(6, 0xE0, 0x10BC, source.string()) && cached_bytes(undersized) == 0, "Single image exceeded the total cache budget");
}

void test_logo_identity() {
    require(LogoHelper::matches_service("d210_Dlf_128x128.png", 0xD210, "Dlf", "Dlf"), "Broadcast station logo name was not recognized");
    require(LogoHelper::matches_service("d220_Dlf_Kult_128x128.png", 0xD220, "Dlf Kultur", "Dlf Kult"), "A short service label did not match its logo");
    require(!LogoHelper::matches_service("d210_Nachrichten_128x128.png", 0xD210, "Dlf", "Dlf"), "A programme image was associated with a station");
    require(!LogoHelper::matches_service("d220_Dlf_128x128.png", 0xD210, "Dlf", "Dlf"), "A different SID was accepted");
    require(!LogoHelper::matches_service("d210_Dlf_320x240.png", 0xD210, "Dlf", "Dlf"), "A rectangular logo name was accepted");
    require(!LogoHelper::matches_service("d210_Dlf_0x0.png", 0xD210, "Dlf", "Dlf"), "An empty logo size was accepted");
    require(LogoHelper::image_info({0xFF, 0xD8, 0xFF}).first == 0, "Truncated image headers were accepted");
    const std::vector<uint8_t> jpeg_header{0xFF, 0xD8, 0xFF, 0xC0, 0, 11, 8, 0, 32, 0, 32, 1, 1, 0x11, 0, 0xFF, 0xD9};
    require(LogoHelper::image_info(jpeg_header) == std::pair<uint16_t, std::string>{32, "jpg"}, "Square JPEG dimensions were not recognized");
}
}

int main() {
    const auto directory = std::filesystem::temp_directory_path() / ("dab-logo-cache-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);

    try {
        test_persistence(directory);
        test_logo_identity();
        test_configured_limit(directory);
        std::filesystem::remove_all(directory);
        std::cout << "Station logo cache tests passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::filesystem::remove_all(directory);
        std::cerr << error.what() << '\n';
        return 1;
    }
}
