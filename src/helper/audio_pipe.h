#ifndef AUDIO_PIPE_H
#define AUDIO_PIPE_H

#include <cstdint>
#include <chrono>
#include <string>
#include <vector>
#include "logger.h"

class AudioPipe {
public:
    explicit AudioPipe(int tuner_id, int buffer_bytes = 0, const std::string &runtime_directory = "/tmp/dab-daemon");

    ~AudioPipe();

    std::string get_path() const;

    void write(const std::vector<uint8_t> &data);

    void discard_buffered();

    void close();

private:
    const int buffer_bytes;
    std::string path;
    int file_descriptor = -1;
    uint64_t dropped_frames = 0;
    std::chrono::steady_clock::time_point next_overflow_log{};
    Logger logger{"AUDIO"};

    void create();
};

#endif //AUDIO_PIPE_H
