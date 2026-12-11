#include "audio_mute.h"

#include <chrono>
#include <iostream>
#include <stdexcept>

namespace {
void require(const bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}
}

int main() {
    try {
        using namespace std::chrono;
        AudioMute mute;
        const auto start = AudioMute::Clock::time_point{};
        for (int step = 0; step <= 3; step++) {
            mute.update(true, true, 100, start + milliseconds(step * 100));
        }
        require(!mute.is_muted(), "Good acquisition did not unmute");
        // The Combox has measured 280-358 ms between fresh, good snapshots.
        mute.update(true, true, 100, start + milliseconds(650));
        require(!mute.is_muted(), "A delayed fresh good snapshot inserted a dropout");
        mute.update(true, true, 100, start + milliseconds(1150));
        require(!mute.is_muted(), "The supported polling interval muted good audio");
        mute.update(true, true, 100, start + milliseconds(1651));
        require(mute.is_muted(), "An actually stale interval reused old acquisition");
        for (int step = 1; step <= 3; step++) {
            mute.update(true, true, 100, start + milliseconds(1651 + step * 100));
        }
        require(!mute.is_muted(), "Recovery after a stale interval failed");
        mute.update(false, true, 0, start + milliseconds(2000));
        require(mute.is_muted(), "Lost lock did not mute immediately");
        for (int step = 0; step <= 3; step++) {
            mute.update(true, true, 100, start + milliseconds(2100 + step * 100));
        }
        require(!mute.is_muted(), "Good reception did not recover");
        mute.update(true, false, 0, start + milliseconds(2450));
        require(mute.is_muted(), "Missing quality data passed audio");
        for (int step = 0; step <= 3; step++) {
            mute.update(true, true, 100, start + milliseconds(2500 + step * 100));
        }
        mute.update(true, true, 810, start + milliseconds(2850));
        require(mute.is_muted(), "Bad CER did not mute immediately");
        std::cout << "AUDIO_MUTE_TIMING_PASS\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
