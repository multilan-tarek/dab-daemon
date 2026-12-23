#include "runtime_options.h"

#include <charconv>
#include <filesystem>
#include <set>
#include <stdexcept>
#include <string_view>

namespace {
int integer(const std::string_view text, const int maximum, const std::string &option) {
    int value = 0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);

    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || value < 0 || value > maximum) {
        throw std::runtime_error(option + " must be an integer between 0 and " + std::to_string(maximum));
    }

    return value;
}

std::string directory(const std::string &text, const std::string &option) {
    const std::filesystem::path path(text);

    if (!path.is_absolute() || text.find('\0') != std::string::npos) {
        throw std::runtime_error(option + " requires an absolute directory path");
    }

    return path.lexically_normal().string();
}
}

RuntimeOptions parse_runtime_options(const int argc, char **argv) {
    RuntimeOptions options;
    std::set<std::string> seen;

    for (int index = 1; index < argc; index++) {
        const std::string option(argv[index]);

        if (!seen.insert(option).second) {
            throw std::runtime_error("Duplicate argument: " + option);
        }

        if (option == "--help" || option == "-h") {
            options.help = true;
            return options;
        }

        if (option == "--debug") {
            options.debug = true;
            continue;
        }

        if (option != "--audio-buffer-kib" && option != "--receiver-priority" && option != "--runtime-dir" && option != "--ensemble-cache-dir" && option != "--logo-cache-dir" && option != "--logo-cache-max-kib") {
            throw std::runtime_error("Unknown argument: " + option);
        }

        if (++index == argc) {
            throw std::runtime_error("Missing value for " + option);
        }

        const std::string value(argv[index]);

        if (option == "--audio-buffer-kib") {
            options.audio_buffer_bytes = integer(value, 16384, option) * 1024;
        } else if (option == "--receiver-priority") {
            options.receiver_priority = integer(value, 99, option);
        } else if (option == "--runtime-dir") {
            options.runtime_directory = directory(value, option);
        } else if (option == "--ensemble-cache-dir") {
            options.ensemble_cache_directory = directory(value, option);
        } else if (option == "--logo-cache-dir") {
            options.logo_cache_directory = directory(value, option);
        } else {
            options.logo_cache_max_bytes = static_cast<uint64_t>(integer(value, 1048576, option)) * 1024;
        }
    }

    return options;
}
