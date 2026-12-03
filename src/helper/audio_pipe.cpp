#include "audio_pipe.h"
#include <array>
#include <cerrno>
#include <filesystem>
#include <format>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

AudioPipe::AudioPipe(const int tuner_id, const int buffer_bytes, const std::string &runtime_directory)
    : buffer_bytes(buffer_bytes) {
    logger.set_id(tuner_id);
    path = (std::filesystem::path(runtime_directory) / std::format("tuner-{}/audio", tuner_id)).string();
    create();
}

AudioPipe::~AudioPipe() {
    close();
    std::filesystem::remove(path);
    std::filesystem::remove(std::filesystem::path(path).parent_path());
}

std::string AudioPipe::get_path() const {
    return path;
}

void AudioPipe::write(const std::vector<uint8_t> &data) {
    if (file_descriptor < 0) {
        file_descriptor = open(path.c_str(), O_WRONLY | O_NONBLOCK | O_CLOEXEC);

        if (file_descriptor < 0) {
            return;
        }

        if (buffer_bytes > 0 && fcntl(file_descriptor, F_SETPIPE_SZ, buffer_bytes) < 0) {
            logger.warning(std::format("Cannot resize audio FIFO to {} bytes: {}; retaining current capacity", buffer_bytes, std::strerror(errno)));
        }

        const int effective_bytes = fcntl(file_descriptor, F_GETPIPE_SZ);
        logger.info(std::format("Connected: {} requested_buffer_bytes={} effective_buffer_bytes={}", path, buffer_bytes, effective_bytes));
    }

    size_t offset = 0;

    while (offset < data.size()) {
        const ssize_t written = ::write(file_descriptor, data.data() + offset, data.size() - offset);

        if (written > 0) {
            offset += static_cast<size_t>(written);
            continue;
        }

        if (written < 0 && errno == EINTR) {
            continue;
        }

        if (written < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            dropped_frames++;
            const auto now = std::chrono::steady_clock::now();

            if (now >= next_overflow_log) {
                logger.warning(std::format("FIFO full; dropped_frames={} remaining_bytes={}", dropped_frames, data.size() - offset));
                next_overflow_log = now + std::chrono::seconds(1);
            }

            return;
        }

        if (written < 0 && errno != EPIPE) {
            logger.warning(std::format("Write failed: {}", std::strerror(errno)));
        }

        close();
        return;
    }
}

void AudioPipe::discard_buffered() {
    const int reader = open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (reader < 0) {
        return;
    }

    std::array<uint8_t, 4096> buffer{};
    while (true) {
        const auto received = ::read(reader, buffer.data(), buffer.size());
        if (received > 0 || (received < 0 && errno == EINTR)) {
            continue;
        }
        break;
    }
    ::close(reader);
}

void AudioPipe::close() {
    if (file_descriptor >= 0) {
        ::close(file_descriptor);
        file_descriptor = -1;
        logger.info("Disconnected");
    }
}

void AudioPipe::create() {
    const std::filesystem::path pipe_path(path);
    std::filesystem::create_directories(pipe_path.parent_path());

    if (std::filesystem::exists(pipe_path)) {
        std::filesystem::remove(pipe_path);
    }

    if (mkfifo(path.c_str(), 0666) != 0) {
        logger.error(std::format("Could not create {}: {}", path, std::strerror(errno)));
    } else {
        logger.info(std::format("Created: {}", path));
    }
}
