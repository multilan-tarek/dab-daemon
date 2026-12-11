#ifndef DAB_DAEMON_SPI_WORKER_H
#define DAB_DAEMON_SPI_WORKER_H

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

// Keep complete MOT objects and cache work away from the receiver's USB loop.
class SPIWorker {
public:
    SPIWorker();

    ~SPIWorker();

    bool submit(std::function<void()> action, size_t bytes = 0);

    void reset(const std::function<void()> &action);

    void stop();

private:
    struct Work {
        std::function<void()> action;
        size_t bytes;
        uint64_t generation;
    };

    static constexpr size_t MAX_QUEUED_BYTES = 4 * 1024 * 1024;
    static constexpr size_t MAX_QUEUED_ITEMS = 64;
    std::mutex mutex;
    std::mutex execution_mutex;
    std::condition_variable changed;
    std::deque<Work> queue;
    size_t queued_bytes = 0;
    uint64_t generation = 0;
    bool stopping = false;
    std::thread thread;

    void handle();
};

#endif //DAB_DAEMON_SPI_WORKER_H
