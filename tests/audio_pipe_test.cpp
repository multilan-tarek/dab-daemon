#include "../src/helper/audio_pipe.h"

#include <array>
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <filesystem>
#include <stdexcept>
#include <unistd.h>

namespace {
void check(const bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}
}

int main() {
    std::signal(SIGPIPE, SIG_IGN);
    AudioPipe pipe(1000000 + getpid(), 4096);
    pipe.write({1, 2, 3});
    const int reader = open(pipe.get_path().c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    check(reader >= 0, "Cannot open isolated audio FIFO");
    const std::vector<uint8_t> frame(3000, 0x5a);
    pipe.write(frame);
    check(fcntl(reader, F_GETPIPE_SZ) == sysconf(_SC_PAGESIZE), "Requested FIFO capacity not available");
    std::array<uint8_t, 4096> received{};
    check(read(reader, received.data(), received.size()) == 3000, "Audio frame was lost while resizing FIFO");
    check(received.front() == 0x5a && received[2999] == 0x5a, "FIFO audio was corrupted");
    pipe.write(frame);
    pipe.discard_buffered();
    check(read(reader, received.data(), received.size()) == -1 && errno == EAGAIN, "Station change retained stale audio");
    pipe.close();
    pipe.write(frame);
    check(read(reader, received.data(), received.size()) == 3000, "FIFO reconnect lost audio");
    ::close(reader);
    pipe.close();

    AudioPipe large_pipe(2000000 + getpid(), 16 * 1024 * 1024);
    const int large_reader = open(large_pipe.get_path().c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    check(large_reader >= 0, "Cannot open large isolated FIFO");
    large_pipe.write(frame);
    check(read(large_reader, received.data(), received.size()) == 3000, "Denied resize stopped audio delivery");
    ::close(large_reader);

    const auto runtime_directory = std::filesystem::temp_directory_path() / ("dab-runtime-test-" + std::to_string(getpid()));
    {
        const AudioPipe relocated(0, 4096, runtime_directory.string());
        check(relocated.get_path() == (runtime_directory / "tuner-0/audio").string(), "Configured runtime directory was ignored");
        check(std::filesystem::exists(relocated.get_path()), "Relocated FIFO was not created");
    }
    check(!std::filesystem::exists(runtime_directory / "tuner-0"), "Relocated FIFO was not removed");
    std::filesystem::remove(runtime_directory);

    return 0;
}
