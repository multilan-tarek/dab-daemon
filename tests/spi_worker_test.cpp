#include "../src/helper/spi_worker.h"
#include <atomic>
#include <chrono>
#include <future>
#include <iostream>
#include <stdexcept>

namespace {
using namespace std::chrono_literals;

void require(const bool value, const char *message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

void test_bounded_nonblocking_queue() {
    SPIWorker worker;
    std::promise<void> entered;
    std::promise<void> release;
    auto gate = release.get_future().share();
    require(worker.submit([&] {
        entered.set_value();
        gate.wait();
    }),
        "Initial work rejected");
    entered.get_future().wait();
    std::atomic_uint completed = 0;
    const auto start = std::chrono::steady_clock::now();
    require(worker.submit([&] {
        completed++;
    },
                4 * 1024 * 1024),
        "Bounded object rejected");
    require(!worker.submit([] {
    },
                1),
        "Byte budget exceeded");
    for (unsigned index = 1; index < 64; index++) {
        require(worker.submit([&] {
            completed++;
        }),
            "Small queue item rejected early");
    }
    require(!worker.submit([] {
    }),
        "Item budget exceeded");
    const bool returned_while_busy = std::chrono::steady_clock::now() - start < 100ms;
    release.set_value();
    require(returned_while_busy, "Submitting metadata waited for processing");
    // Reset must wait for current work, discard pending work, and serialize its action.
    worker.reset([&] {
        completed = 1000;
    });
    std::promise<void> drained;
    require(worker.submit([&] {
        drained.set_value();
    }),
        "Work rejected after reset");
    require(drained.get_future().wait_for(2s) == std::future_status::ready, "Worker did not resume");
    require(completed == 1000, "Stale queued work ran after reset");
    worker.stop();
    require(!worker.submit([] {
    }),
        "Stopped worker accepted work");
}

void test_reset_waits_for_current_object() {
    SPIWorker worker;
    std::promise<void> entered;
    std::promise<void> release;
    auto gate = release.get_future().share();
    std::atomic_uint state = 0;
    worker.submit([&] {
        entered.set_value();
        gate.wait();
        state = 1;
    });
    entered.get_future().wait();
    auto resetting = std::async(std::launch::async, [&] {
        worker.reset([&] {
            state = 2;
        });
    });
    const bool waited = resetting.wait_for(20ms) == std::future_status::timeout;
    release.set_value();
    resetting.get();
    require(waited && state == 2, "Reset raced the in-flight metadata object");
}
}

int main() {
    try {
        test_bounded_nonblocking_queue();
        test_reset_waits_for_current_object();
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "SPI worker scheduling and reset passed\n";
}
