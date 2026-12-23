cmake_minimum_required(VERSION 4.2)
project(dab_deamon)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(DAB_ENABLE_AAC "Build DAB+ AAC audio support" ON)
option(DAB_ENABLE_MP2 "Build DAB MPEG Layer II audio support" ON)
option(DAB_ENABLE_SLIDESHOW "Build MOT SlideShow support" ON)
option(DAB_ENABLE_SPI "Build SPI/EPG support" ON)
option(DAB_ENABLE_LOGO_CACHE "Cache received station logos on disk" ON)
option(DAB_ENABLE_JOURNALINE "Build Journaline support" ON)
option(DAB_ENABLE_TPEG "Build TPEG support" ON)
option(DAB_ENABLE_EWS "Build Emergency Warning System support" ON)
option(DAB_ENABLE_FIDC "Build FIG Type 5 / FIDC support" ON)
option(DAB_ENABLE_ANNOUNCEMENTS "Build announcement support/signalling" ON)
option(DAB_ENABLE_SERVICE_LINKING "Build service linking support" ON)
option(DAB_ENABLE_FREQUENCY_INFO "Build frequency information support" ON)
option(DAB_ENABLE_SEEK "Build directional Band III ensemble seeking" ON)
option(DAB_ENABLE_FAST_SCAN "Build fast scan support" ON)
option(DAB_ENABLE_FULL_SCAN "Build full scan support" ON)
option(DAB_ENABLE_DIAGNOSTICS "Build diagnostics/statistics D-Bus support" ON)

set(DAB_RECEIVER_REALTIME_PRIORITY "0" CACHE STRING "Receiver-only SCHED_RR priority; 0 keeps normal scheduling")
if(NOT DAB_RECEIVER_REALTIME_PRIORITY MATCHES "^(0|[1-9][0-9]?)$")
    message(FATAL_ERROR "DAB_RECEIVER_REALTIME_PRIORITY must be an integer from 0 to 99")
endif()
set_source_files_properties(src/handler/tuner_handler.cpp PROPERTIES
        COMPILE_DEFINITIONS "DAB_RECEIVER_REALTIME_PRIORITY=${DAB_RECEIVER_REALTIME_PRIORITY}"
)

# This per-symbol hot path must inline the Galois-field reduction on SH4.
set_source_files_properties(src/decoder/fec/decode_rs_char.c PROPERTIES
        COMPILE_OPTIONS "$<$<CONFIG:Release>:-O3>"
)

find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)
pkg_check_modules(SDBUSCPP REQUIRED IMPORTED_TARGET sdbus-c++)
pkg_check_modules(LIBUSB REQUIRED IMPORTED_TARGET libusb-1.0)

set(DAB_SOURCES
        src/main.cpp
        src/config/runtime_options.cpp
        src/config/runtime_options.h
        src/handler/usb_handler.cpp
        src/handler/usb_handler.h
        src/handler/main_handler.cpp
        src/handler/main_handler.h
        src/helper/partial.h
        src/helper/dbus_text.cpp
        src/helper/dbus_text.h
        src/handler/tuner_handler.cpp
        src/handler/tuner_handler.h
        src/handler/dbus_handler.cpp
        src/handler/dbus_handler.h
        src/config/features.h
        src/helper/tuner_helper.cpp
        src/helper/tuner_helper.h
        src/helper/ensemble_cache.cpp
        src/helper/ensemble_cache.h
        src/helper/signal_quality_filter.cpp
        src/helper/signal_quality_filter.h
        src/helper/signal_metrics.h
        src/helper/dab_channels.h
        src/decoder/fic_decoder.cpp
        src/decoder/fic_decoder.h
        src/decoder/pad_decoder.cpp
        src/decoder/pad_decoder.h
        src/decoder/dynamic_label_decoder.cpp
        src/decoder/dynamic_label_decoder.h
        src/helper/logger.cpp
        src/helper/logger.h
)

if(DAB_ENABLE_AAC)
    list(APPEND DAB_SOURCES
            src/decoder/msc_decoder.cpp
            src/decoder/msc_decoder.h
            src/encoder/loas_encoder.cpp
            src/encoder/loas_encoder.h
    )
endif()

if(DAB_ENABLE_AAC OR DAB_ENABLE_SPI OR DAB_ENABLE_JOURNALINE OR DAB_ENABLE_TPEG)
    list(APPEND DAB_SOURCES
            src/decoder/fec/decode_rs_char.c
            src/decoder/fec/init_rs_char.c
    )
endif()

if(DAB_ENABLE_MP2)
    list(APPEND DAB_SOURCES
            src/decoder/mp2_decoder.cpp
            src/decoder/mp2_decoder.h
    )
endif()

if(DAB_ENABLE_AAC OR DAB_ENABLE_MP2)
    list(APPEND DAB_SOURCES
            src/helper/audio_pipe.cpp
            src/helper/audio_pipe.h
            src/helper/audio_mute.cpp
            src/helper/audio_mute.h
            src/helper/audio_statistics.h
    )
endif()

if(DAB_ENABLE_SLIDESHOW)
    list(APPEND DAB_SOURCES
            src/decoder/slideshow_decoder.cpp
            src/decoder/slideshow_decoder.h
            src/helper/slideshow_file.cpp
            src/helper/slideshow_file.h
    )
endif()

if(DAB_ENABLE_SPI OR DAB_ENABLE_JOURNALINE OR DAB_ENABLE_TPEG)
    list(APPEND DAB_SOURCES
            src/decoder/packet_decoder.cpp
            src/decoder/packet_decoder.h
    )
endif()

if(DAB_ENABLE_SPI)
    list(APPEND DAB_SOURCES
            src/decoder/mot_decoder.cpp
            src/decoder/mot_decoder.h
            src/decoder/spi_decoder.cpp
            src/decoder/spi_decoder.h
            src/helper/spi_worker.cpp
            src/helper/spi_worker.h
            src/helper/spi_file.cpp
            src/helper/spi_file.h
            src/helper/logo_helper.cpp
            src/helper/logo_helper.h
            src/helper/spi_group_helper.cpp
            src/helper/spi_group_helper.h
    )
endif()

if(DAB_ENABLE_JOURNALINE)
    list(APPEND DAB_SOURCES
            src/decoder/journaline_decoder.cpp
            src/decoder/journaline_decoder.h
    )
endif()

if(DAB_ENABLE_SPI AND DAB_ENABLE_LOGO_CACHE)
    list(APPEND DAB_SOURCES
            src/helper/logo_cache.cpp
            src/helper/logo_cache.h
    )
endif()

if(DAB_ENABLE_TPEG)
    list(APPEND DAB_SOURCES
            src/decoder/tpeg_decoder.cpp
            src/decoder/tpeg_decoder.h
            src/decoder/tpeg_content_decoder.cpp
            src/decoder/tpeg_content_decoder.h
    )
endif()

add_executable(dab_deamon ${DAB_SOURCES})

target_compile_definitions(dab_deamon PRIVATE
        DAB_ENABLE_AAC=$<BOOL:${DAB_ENABLE_AAC}>
        DAB_ENABLE_MP2=$<BOOL:${DAB_ENABLE_MP2}>
        DAB_ENABLE_SLIDESHOW=$<BOOL:${DAB_ENABLE_SLIDESHOW}>
        DAB_ENABLE_SPI=$<BOOL:${DAB_ENABLE_SPI}>
        DAB_ENABLE_LOGO_CACHE=$<BOOL:${DAB_ENABLE_LOGO_CACHE}>
        DAB_ENABLE_JOURNALINE=$<BOOL:${DAB_ENABLE_JOURNALINE}>
        DAB_ENABLE_TPEG=$<BOOL:${DAB_ENABLE_TPEG}>
        DAB_ENABLE_EWS=$<BOOL:${DAB_ENABLE_EWS}>
        DAB_ENABLE_FIDC=$<BOOL:${DAB_ENABLE_FIDC}>
        DAB_ENABLE_ANNOUNCEMENTS=$<BOOL:${DAB_ENABLE_ANNOUNCEMENTS}>
        DAB_ENABLE_SERVICE_LINKING=$<BOOL:${DAB_ENABLE_SERVICE_LINKING}>
        DAB_ENABLE_FREQUENCY_INFO=$<BOOL:${DAB_ENABLE_FREQUENCY_INFO}>
        DAB_ENABLE_SEEK=$<BOOL:${DAB_ENABLE_SEEK}>
        DAB_ENABLE_FAST_SCAN=$<BOOL:${DAB_ENABLE_FAST_SCAN}>
        DAB_ENABLE_FULL_SCAN=$<BOOL:${DAB_ENABLE_FULL_SCAN}>
        DAB_ENABLE_DIAGNOSTICS=$<BOOL:${DAB_ENABLE_DIAGNOSTICS}>
)

target_link_libraries(dab_deamon PRIVATE
        PkgConfig::SDBUSCPP
        PkgConfig::LIBUSB
        Threads::Threads
)

if(DAB_ENABLE_SPI OR DAB_ENABLE_JOURNALINE)
    find_package(ZLIB REQUIRED)
    target_link_libraries(dab_deamon PRIVATE ZLIB::ZLIB)
endif()

include(CTest)
if(BUILD_TESTING AND (DAB_ENABLE_AAC OR DAB_ENABLE_MP2))
    add_executable(dab_audio_pipe_tests tests/audio_pipe_test.cpp src/helper/audio_pipe.cpp src/helper/logger.cpp)
    target_link_libraries(dab_audio_pipe_tests PRIVATE Threads::Threads)
    add_test(NAME audio_pipe COMMAND dab_audio_pipe_tests)
endif()
if(BUILD_TESTING)
    add_executable(dab_runtime_options_tests tests/runtime_options_test.cpp src/config/runtime_options.cpp)
    add_test(NAME runtime_options COMMAND dab_runtime_options_tests)
    add_executable(dab_ensemble_cache_tests tests/ensemble_cache_test.cpp
            src/helper/ensemble_cache.cpp src/helper/logger.cpp)
    add_test(NAME ensemble_cache COMMAND dab_ensemble_cache_tests)
    add_test(NAME cli_help COMMAND dab_deamon --help)
    add_test(NAME cli_buffer_invalid COMMAND dab_deamon --audio-buffer-kib 16385)
    add_test(NAME cli_buffer_missing COMMAND dab_deamon --audio-buffer-kib)
    add_test(NAME cli_buffer_malformed COMMAND dab_deamon --audio-buffer-kib 256junk)
    add_test(NAME cli_buffer_duplicate COMMAND dab_deamon --audio-buffer-kib 256 --audio-buffer-kib 512)
    set_tests_properties(cli_buffer_invalid cli_buffer_missing cli_buffer_malformed cli_buffer_duplicate PROPERTIES WILL_FAIL TRUE)
endif()
if(BUILD_TESTING AND (DAB_ENABLE_AAC OR DAB_ENABLE_MP2))
    add_executable(dab_audio_mute_timing_tests tests/audio_mute_timing_test.cpp src/helper/audio_mute.cpp)
    target_include_directories(dab_audio_mute_timing_tests PRIVATE src/helper)
    add_test(NAME audio_mute_timing COMMAND dab_audio_mute_timing_tests)
endif()

if(BUILD_TESTING AND DAB_ENABLE_SPI AND DAB_ENABLE_LOGO_CACHE)
    add_executable(dab_logo_cache_tests tests/logo_cache_test.cpp
            src/helper/logo_cache.cpp src/helper/logo_helper.cpp src/helper/logger.cpp)
    target_include_directories(dab_logo_cache_tests PRIVATE src/helper)
    target_link_libraries(dab_logo_cache_tests PRIVATE ZLIB::ZLIB)
    add_test(NAME logo_cache COMMAND dab_logo_cache_tests)
endif()

if(BUILD_TESTING AND DAB_ENABLE_SPI)
    set(DAB_LOGO_TEST_SOURCES ${DAB_SOURCES})
    list(REMOVE_ITEM DAB_LOGO_TEST_SOURCES src/main.cpp)
    add_executable(dab_service_logo_tests tests/service_logo_test.cpp ${DAB_LOGO_TEST_SOURCES})
    target_compile_definitions(dab_service_logo_tests PRIVATE $<TARGET_PROPERTY:dab_deamon,COMPILE_DEFINITIONS>)
    target_compile_options(dab_service_logo_tests PRIVATE -fno-access-control)
    target_link_options(dab_service_logo_tests PRIVATE -Wl,--wrap=libusb_bulk_transfer)
    target_link_libraries(dab_service_logo_tests PRIVATE $<TARGET_PROPERTY:dab_deamon,LINK_LIBRARIES>)
    add_test(NAME service_logos COMMAND dab_service_logo_tests)
endif()

if(BUILD_TESTING AND DAB_ENABLE_SPI)
    add_executable(dab_spi_aggregate_tests tests/spi_aggregate_test.cpp src/decoder/spi_decoder.cpp src/helper/spi_group_helper.cpp)
    add_test(NAME spi_aggregates COMMAND dab_spi_aggregate_tests)
endif()

if(BUILD_TESTING AND DAB_ENABLE_SPI)
    add_executable(dab_spi_worker_tests tests/spi_worker_test.cpp src/helper/spi_worker.cpp)
    target_link_libraries(dab_spi_worker_tests PRIVATE Threads::Threads)
    add_test(NAME spi_worker COMMAND dab_spi_worker_tests)
endif()

if(BUILD_TESTING)
    add_executable(dab_tuner_background_tests tests/tuner_background_test.cpp src/helper/tuner_helper.cpp src/helper/logger.cpp)
    target_include_directories(dab_tuner_background_tests PRIVATE src/helper)
    target_compile_definitions(dab_tuner_background_tests PRIVATE $<TARGET_PROPERTY:dab_deamon,COMPILE_DEFINITIONS>)
    target_link_libraries(dab_tuner_background_tests PRIVATE PkgConfig::LIBUSB Threads::Threads)
    add_test(NAME tuner_background COMMAND dab_tuner_background_tests)
endif()

if(BUILD_TESTING AND (DAB_ENABLE_AAC OR DAB_ENABLE_SPI OR DAB_ENABLE_JOURNALINE OR DAB_ENABLE_TPEG))
    configure_file(src/decoder/fec/decode_rs_char.c rs_reference.c COPYONLY)
    add_library(dab_rs_reference OBJECT "${CMAKE_CURRENT_BINARY_DIR}/rs_reference.c")
    target_include_directories(dab_rs_reference PRIVATE src/decoder/fec)
    target_compile_definitions(dab_rs_reference PRIVATE decode_rs_char=decode_rs_os)
    target_compile_options(dab_rs_reference PRIVATE -Os)
    add_library(dab_rs_optimized OBJECT src/decoder/fec/decode_rs_char.c)
    target_compile_definitions(dab_rs_optimized PRIVATE decode_rs_char=decode_rs_o3)
    target_compile_options(dab_rs_optimized PRIVATE -O3)
    add_executable(dab_rs_optimization_tests tests/rs_optimization_test.c src/decoder/fec/init_rs_char.c
            $<TARGET_OBJECTS:dab_rs_reference> $<TARGET_OBJECTS:dab_rs_optimized>)
    target_include_directories(dab_rs_optimization_tests PRIVATE src/decoder/fec)
    add_test(NAME rs_optimization COMMAND dab_rs_optimization_tests)

    add_library(dab_rs_syndrome_reference OBJECT tests/rs_reference/init_rs_char.c tests/rs_reference/decode_rs_char.c)
    target_compile_definitions(dab_rs_syndrome_reference PRIVATE
            init_rs_char=reference_init_rs_char free_rs_char=reference_free_rs_char decode_rs_char=reference_decode_rs_char)
    target_compile_options(dab_rs_syndrome_reference PRIVATE -O3)
    add_executable(dab_rs_syndrome_tests tests/rs_syndrome_test.c
            src/decoder/fec/init_rs_char.c src/decoder/fec/decode_rs_char.c
            $<TARGET_OBJECTS:dab_rs_syndrome_reference>)
    target_include_directories(dab_rs_syndrome_tests PRIVATE src/decoder/fec)
    target_compile_options(dab_rs_syndrome_tests PRIVATE -UNDEBUG)
    target_link_options(dab_rs_syndrome_tests PRIVATE -Wl,--wrap=malloc -Wl,--wrap=calloc)
    add_test(NAME rs_syndromes COMMAND dab_rs_syndrome_tests)
endif()

if(BUILD_TESTING AND DAB_ENABLE_AAC)
    add_executable(dab_loas_encoder_tests tests/loas_encoder_test.cpp tests/loas_reference.cpp src/encoder/loas_encoder.cpp)
    add_test(NAME loas_encoder COMMAND dab_loas_encoder_tests)
endif()

if(BUILD_TESTING)
    add_executable(dab_dbus_text_tests tests/dbus_text_test.cpp src/helper/dbus_text.cpp)
    add_test(NAME dbus_text COMMAND dab_dbus_text_tests)
endif()

if(BUILD_TESTING AND DAB_ENABLE_SPI AND DAB_ENABLE_SLIDESHOW)
    find_program(DBUS_RUN_SESSION_EXECUTABLE dbus-run-session REQUIRED)
    add_executable(dab_dbus_slideshow_tests tests/dbus_slideshow_test.cpp ${DAB_LOGO_TEST_SOURCES})
    target_compile_definitions(dab_dbus_slideshow_tests PRIVATE $<TARGET_PROPERTY:dab_deamon,COMPILE_DEFINITIONS>)
    target_compile_options(dab_dbus_slideshow_tests PRIVATE -fno-access-control)
    target_link_options(dab_dbus_slideshow_tests PRIVATE -Wl,--wrap=libusb_bulk_transfer)
    target_link_libraries(dab_dbus_slideshow_tests PRIVATE $<TARGET_PROPERTY:dab_deamon,LINK_LIBRARIES>)
    add_test(NAME dbus_slideshow COMMAND ${DBUS_RUN_SESSION_EXECUTABLE} -- $<TARGET_FILE:dab_dbus_slideshow_tests>)
endif()

if(BUILD_TESTING AND DAB_ENABLE_EWS)
    add_executable(dab_fic_ews_tests tests/fic_ews_test.cpp src/decoder/fic_decoder.cpp)
    target_compile_definitions(dab_fic_ews_tests PRIVATE $<TARGET_PROPERTY:dab_deamon,COMPILE_DEFINITIONS>)
    target_include_directories(dab_fic_ews_tests PRIVATE src/decoder)
    target_link_libraries(dab_fic_ews_tests PRIVATE Threads::Threads)
    add_test(NAME fic_ews COMMAND dab_fic_ews_tests)
endif()

if(BUILD_TESTING)
    find_program(DBUS_RUN_SESSION_EXECUTABLE dbus-run-session REQUIRED)
    set(DAB_RECEPTION_TEST_SOURCES ${DAB_SOURCES})
    list(REMOVE_ITEM DAB_RECEPTION_TEST_SOURCES src/main.cpp)
    add_executable(dab_reception_tests tests/tuner_reception_test.cpp ${DAB_RECEPTION_TEST_SOURCES})
    target_compile_definitions(dab_reception_tests PRIVATE $<TARGET_PROPERTY:dab_deamon,COMPILE_DEFINITIONS>)
    target_compile_options(dab_reception_tests PRIVATE -fno-access-control)
    target_link_options(dab_reception_tests PRIVATE
            -Wl,--wrap=libusb_bulk_transfer
            -Wl,--wrap=_ZNK11TunerHelper8power_upEv
            -Wl,--wrap=_ZN11TunerHelper13set_frequencyEj
            -Wl,--wrap=_ZN11TunerHelper15open_subchannelEh
            -Wl,--wrap=_ZNK11TunerHelper17get_signal_statusEv
            -Wl,--wrap=_ZNK11TunerHelper9read_dataEv)
    target_link_libraries(dab_reception_tests PRIVATE $<TARGET_PROPERTY:dab_deamon,LINK_LIBRARIES>)
    add_test(NAME reception COMMAND ${DBUS_RUN_SESSION_EXECUTABLE} -- $<TARGET_FILE:dab_reception_tests>)
    set_tests_properties(reception PROPERTIES TIMEOUT 20)
endif()
