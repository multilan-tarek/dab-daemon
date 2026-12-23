#include <atomic>
#include <iostream>
#include <csignal>
#include <exception>
#include "config/runtime_options.h"
#include "handler/main_handler.h"
#include "helper/logger.h"

std::atomic_bool running{true};

void signal_handler(const int signal) {
    if (signal == SIGINT || signal == SIGTERM) {
        running = false;
    }
}

int main(const int argc, char *argv[]) {
    RuntimeOptions options;

    try {
        options = parse_runtime_options(argc, argv);
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 2;
    }

    if (options.help) {
        std::cout << "Usage: dab_deamon [--debug] [--audio-buffer-kib KIB] [--receiver-priority N]\n"
                     "                  [--runtime-dir DIR] [--ensemble-cache-dir DIR]\n"
                     "                  [--logo-cache-dir DIR] [--logo-cache-max-kib KIB]\n"
                     "--audio-buffer-kib 0-16384: per-tuner encoded FIFO; 0 keeps the OS default.\n"
                     "--receiver-priority 0-99: receiver-only SCHED_RR; 0 disables it. Default: build setting.\n"
                     "--runtime-dir: absolute path for FIFOs, SlideShow and SPI; default /tmp/dab-daemon.\n"
                     "--ensemble-cache-dir: absolute database directory; default XDG_CACHE_HOME/dab-daemon or HOME/.cache/dab-daemon.\n"
                     "--logo-cache-dir: absolute logo directory; default XDG_CACHE_HOME/dab-daemon/logos or HOME/.cache/dab-daemon/logos.\n"
                     "--logo-cache-max-kib 0-1048576: maximum cached image bytes in KiB; default 32768, 0 disables logo caching.\n"
                     "The OS may round or reject FIFO sizes; effective capacity is logged.\n";
        return 0;
    }

    if (options.debug) {
        Logger::set_level(LogLevel::DEBUG);
    }

    const Logger logger{"MAIN"};
    logger.info("dab_daemon starting");

    std::signal(SIGINT, signal_handler);
    std::signal(SIGTERM, signal_handler);

    const auto main_handler = new MainHandler(options);

    while (running) {
        main_handler->handle();
    }

    delete main_handler;
    logger.info("dab_daemon stopped");

    return 0;
}
