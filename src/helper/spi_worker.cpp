#include "spi_worker.h"
#include <utility>

SPIWorker::SPIWorker()
    : thread(&SPIWorker::handle, this) {
}

SPIWorker::~SPIWorker() {
    stop();
}

bool SPIWorker::submit(std::function<void()> action, const size_t bytes) {
    const std::lock_guard lock(mutex);
    if (stopping || queue.size() >= MAX_QUEUED_ITEMS || bytes > MAX_QUEUED_BYTES - queued_bytes) {
        return false;
    }

    queue.push_back({std::move(action), bytes, generation});
    queued_bytes += bytes;
    changed.notify_one();
    return true;
}

void SPIWorker::reset(const std::function<void()> &action) {
    // Finish the one in-flight object before clearing metadata on a retune.
    const std::lock_guard execution_lock(execution_mutex);
    {
        const std::lock_guard lock(mutex);
        generation++;
        queue.clear();
        queued_bytes = 0;
    }
    action();
}

void SPIWorker::stop() {
    {
        const std::lock_guard lock(mutex);
        stopping = true;
        queue.clear();
        queued_bytes = 0;
    }
    changed.notify_all();
    if (thread.joinable()) {
        thread.join();
    }
}

void SPIWorker::handle() {
    while (true) {
        Work work;
        {
            std::unique_lock lock(mutex);
            changed.wait(lock, [this] {
                return stopping || !queue.empty();
            });
            if (stopping) {
                return;
            }
            work = std::move(queue.front());
            queue.pop_front();
            queued_bytes -= work.bytes;
        }

        const std::lock_guard execution_lock(execution_mutex);
        {
            const std::lock_guard lock(mutex);
            if (stopping || work.generation != generation) {
                continue;
            }
        }
        work.action();
    }
}
