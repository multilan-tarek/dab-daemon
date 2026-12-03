#ifndef DAB_DAEMON_RUNTIME_OPTIONS_H
#define DAB_DAEMON_RUNTIME_OPTIONS_H

#include <string>

struct RuntimeOptions {
    int audio_buffer_bytes = 0;
    int receiver_priority = -1;
    std::string runtime_directory = "/tmp/dab-daemon";
    std::string cache_directory;
    bool debug = false;
    bool help = false;
};

RuntimeOptions parse_runtime_options(int argc, char **argv);

#endif //DAB_DAEMON_RUNTIME_OPTIONS_H
