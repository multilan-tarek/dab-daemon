#include "../src/config/runtime_options.h"

#include <initializer_list>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void check(const bool condition) {
    if (!condition) {
        throw std::runtime_error("Runtime option check failed");
    }
}

RuntimeOptions parse(const std::initializer_list<std::string> arguments) {
    std::vector<std::string> values{"dab_deamon"};
    values.insert(values.end(), arguments);
    std::vector<char *> pointers;

    for (auto &value: values) {
        pointers.push_back(value.data());
    }

    return parse_runtime_options(static_cast<int>(pointers.size()), pointers.data());
}

void rejects(const std::initializer_list<std::string> arguments) {
    bool rejected = false;

    try {
        parse(arguments);
    } catch (const std::runtime_error &) {
        rejected = true;
    }

    check(rejected);
}
}

int main() {
    const auto defaults = parse({});
    check(defaults.audio_buffer_bytes == 0 && defaults.receiver_priority == -1);
    check(defaults.runtime_directory == "/tmp/dab-daemon" && defaults.ensemble_cache_directory.empty() && defaults.logo_cache_directory.empty() && defaults.logo_cache_max_bytes == 32 * 1024 * 1024);
    const auto configured = parse({"--audio-buffer-kib", "256", "--receiver-priority", "16", "--runtime-dir", "/run/example", "--ensemble-cache-dir", "/data/stations", "--logo-cache-dir", "/data/logos", "--logo-cache-max-kib", "2048", "--debug"});
    check(configured.audio_buffer_bytes == 262144 && configured.receiver_priority == 16 && configured.debug);
    check(configured.runtime_directory == "/run/example" && configured.ensemble_cache_directory == "/data/stations" && configured.logo_cache_directory == "/data/logos" && configured.logo_cache_max_bytes == 2 * 1024 * 1024);
    check(parse({"--receiver-priority", "0"}).receiver_priority == 0);
    check(parse({"--receiver-priority", "99"}).receiver_priority == 99);
    check(parse({"--audio-buffer-kib", "16384"}).audio_buffer_bytes == 16777216);
    check(parse({"--audio-buffer-kib", "0"}).audio_buffer_bytes == 0);
    check(parse({"--help"}).help);
    rejects({"--receiver-priority", "100"});
    rejects({"--receiver-priority", "-1"});
    rejects({"--receiver-priority", "2extra"});
    rejects({"--audio-buffer-kib", "16385"});
    rejects({"--audio-buffer-kib", "99999999999999999"});
    rejects({"--runtime-dir", "relative"});
    check(parse({"--logo-cache-max-kib", "0"}).logo_cache_max_bytes == 0);
    check(parse({"--logo-cache-max-kib", "1048576"}).logo_cache_max_bytes == UINT64_C(1073741824));
    rejects({"--ensemble-cache-dir", ""});
    rejects({"--logo-cache-dir", "relative"});
    rejects({"--logo-cache-dir"});
    rejects({"--logo-cache-max-kib", "-1"});
    rejects({"--logo-cache-max-kib", "1048577"});
    rejects({"--logo-cache-max-kib", "4KiB"});
    rejects({"--logo-cache-max-kib"});
    rejects({"--cache-dir", "/tmp/cache"});
    rejects({"--runtime-dir"});
    rejects({"--ensemble-cache-dir", "/tmp/cache", "--ensemble-cache-dir", "/tmp/other"});
    rejects({"--logo-cache-dir", "/tmp/logos", "--logo-cache-dir", "/tmp/other"});
    rejects({"--unknown"});
    return 0;
}
