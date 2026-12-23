#ifndef DAB_DAEMON_RUNTIME_OPTIONS_H
#define DAB_DAEMON_RUNTIME_OPTIONS_H

#include <cstdint>
#include <string>

struct RuntimeOptions {
    int audio_buffer_bytes = 0;
    int receiver_priority = -1;
    std::string runtime_directory = "/tmp/dab-daemon";
    std::string ensemble_cache_directory;
    std::string logo_cache_directory;
    uint64_t logo_cache_max_bytes = 32 * 1024 * 1024;
    bool debug = false;
    bool help = false;
};

RuntimeOptions parse_runtime_options(int argc, char **argv);

#endif //DAB_DAEMON_RUNTIME_OPTIONS_H
