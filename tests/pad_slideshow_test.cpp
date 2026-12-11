#include "pad_decoder.h"
#include "slideshow_decoder.h"
#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {
void require(const bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void process_pad(PADDecoder &decoder, std::vector<uint8_t> data, const uint8_t indicator, const bool ci_present) {
    std::ranges::reverse(data);
    decoder.process(data, {static_cast<uint8_t>(indicator << 4), static_cast<uint8_t>(ci_present ? 2 : 0)});
}

void test_pad_continuations() {
    std::vector<std::pair<int, std::vector<uint8_t>>> received;
    PADDecoder decoder([&](const bool start, const std::vector<uint8_t> &data) {
        received.emplace_back(start ? 2 : 3, data);
    },
        [&](const int type, const std::vector<uint8_t> &data) {
            received.emplace_back(type, data);
        });

    // A 4-byte MOT subfield plus two CIs becomes a 6-byte continuation.
    process_pad(decoder, {12, 0, 1, 2, 3, 4}, 2, true);
    const std::vector<uint8_t> continuation{5, 6, 7, 8, 9, 10};
    process_pad(decoder, continuation, 2, false);
    require(received.size() == 2 && received.back() == std::pair{13, continuation}, "Variable X-PAD continuation lost bytes");

    decoder.reset();
    received.clear();

    // The last subfield determines the application, even when MOT precedes DLS.
    process_pad(decoder, {12, 2, 0, 1, 2, 3, 4, 5, 6, 7, 8}, 2, true);
    const std::vector<uint8_t> mixed_continuation(11, 42);
    process_pad(decoder, mixed_continuation, 2, false);
    require(received.size() == 3 && received.back() == std::pair{3, mixed_continuation}, "Continuation routed to MOT instead of the last DLS subfield");

    decoder.reset();
    received.clear();
    process_pad(decoder, {2, 12, 0, 1, 2, 3, 4, 5, 6, 7, 8}, 2, true);
    process_pad(decoder, mixed_continuation, 2, false);
    require(received.size() == 3 && received.back() == std::pair{13, mixed_continuation}, "Mixed X-PAD continuation lost bytes");

    decoder.reset();
    received.clear();
    process_pad(decoder, {12, 1, 2, 3}, 1, true);
    const std::vector<uint8_t> short_continuation{4, 5, 6, 7};
    process_pad(decoder, short_continuation, 1, false);
    require(received.size() == 2 && received.back() == std::pair{13, short_continuation}, "Short X-PAD continuation must contain four bytes");

    decoder.reset();
    received.clear();
    process_pad(decoder, short_continuation, 1, false);
    require(received.empty(), "Reset must discard the previous continuation");
    process_pad(decoder, {12, 0, 1}, 2, true);
    require(received.empty(), "Truncated X-PAD must not reach the application");
}

uint16_t calculate_crc(const std::vector<uint8_t> &data) {
    uint16_t value = 0xFFFF;

    for (const auto byte: data) {
        value ^= static_cast<uint16_t>(byte) << 8;

        for (int bit = 0; bit < 8; bit++) {
            value = value & 0x8000 ? static_cast<uint16_t>((value << 1) ^ 0x1021) : static_cast<uint16_t>(value << 1);
        }
    }

    return static_cast<uint16_t>(~value);
}

std::vector<uint8_t> make_group(const uint8_t type, const uint16_t id, const uint16_t segment, const bool last, const uint8_t continuity, const std::vector<uint8_t> &data) {
    std::vector<uint8_t> group{
        static_cast<uint8_t>(0x70 | type), static_cast<uint8_t>(continuity << 4),
        static_cast<uint8_t>((segment >> 8) | (last ? 0x80 : 0)), static_cast<uint8_t>(segment),
        0x12, static_cast<uint8_t>(id >> 8), static_cast<uint8_t>(id),
        static_cast<uint8_t>(data.size() >> 8), static_cast<uint8_t>(data.size())};

    group.insert(group.end(), data.begin(), data.end());

    const auto checksum = calculate_crc(group);

    group.push_back(static_cast<uint8_t>(checksum >> 8));
    group.push_back(static_cast<uint8_t>(checksum));

    return group;
}

std::vector<uint8_t> make_header(const size_t body_size, const int64_t expire_time = 0) {
    // ContentName "test", JPEG, TriggerTime NOW.
    std::vector<uint8_t> header{0, 0, 0, 0, 0, 4, 1, 0xCC, 5, 0, 't', 'e', 's', 't', 0x85, 0, 0, 0, 0};

    if (expire_time != 0) {
        const uint32_t mjd = static_cast<uint32_t>(expire_time / 86400 + 40587);
        const uint8_t hour = static_cast<uint8_t>(expire_time % 86400 / 3600);
        const uint8_t minute = static_cast<uint8_t>(expire_time % 3600 / 60);
        header.insert(header.end(), {0x84, static_cast<uint8_t>(0x80 | (mjd >> 10)), static_cast<uint8_t>(mjd >> 2), static_cast<uint8_t>((mjd & 3) << 6 | hour >> 2), static_cast<uint8_t>((hour & 3) << 6 | minute)});
    }

    header[0] = static_cast<uint8_t>(body_size >> 20);
    header[1] = static_cast<uint8_t>(body_size >> 12);
    header[2] = static_cast<uint8_t>(body_size >> 4);
    header[3] = static_cast<uint8_t>((body_size << 4) | (header.size() >> 9));
    header[4] = static_cast<uint8_t>(header.size() >> 1);
    header[5] |= static_cast<uint8_t>((header.size() & 1) << 7);

    return header;
}

void process_group(SlideShowDecoder &decoder, const std::vector<uint8_t> &group) {
    decoder.process(1, {static_cast<uint8_t>(group.size() >> 8), static_cast<uint8_t>(group.size()), 0, 0});
    decoder.process(12, group);
}

void test_slideshow_carousel() {
    const std::vector<uint8_t> image{0xFF, 0xD8, 0xFF, 1, 2, 3, 4, 5, 6};
    const std::vector<uint8_t> first(image.begin(), image.begin() + 3);
    const std::vector<uint8_t> middle(image.begin() + 3, image.begin() + 6);
    const std::vector<uint8_t> last(image.begin() + 6, image.end());
    const auto header = make_header(image.size());
    std::vector<SlideShowDecoder::Slide> slides;
    int displays = 0;
    SlideShowDecoder decoder([&](const auto &slide) {
        slides.push_back(slide);
    },
        [&](const auto &) {
            displays++;
        });

    // Join halfway through a carousel, retain the tail, then fill the missing start.
    process_group(decoder, make_group(4, 7, 1, false, 5, middle));
    process_group(decoder, make_group(4, 7, 2, true, 6, last));
    process_group(decoder, make_group(3, 7, 0, true, 9, header));
    require(slides.empty(), "Incomplete image must not be emitted");
    process_group(decoder, make_group(4, 7, 0, false, 7, first));
    require(slides.size() == 1 && slides.back().data == image && displays == 1, "Carousel restart discarded the previously received tail");
#if DAB_ENABLE_DIAGNOSTICS
    require(decoder.get_statistics().header_parses == 1 && decoder.get_statistics().objects == 1, "SlideShow header must be parsed once per object");
    require(decoder.get_statistics().received_segments == 3 && decoder.get_statistics().total_segments == 3, "SlideShow progress must count unique segments");
#endif

    // Unchanged objects are repeated with different group continuity indices.
    process_group(decoder, make_group(3, 7, 0, true, 10, header));
    process_group(decoder, make_group(4, 7, 0, false, 8, first));
    process_group(decoder, make_group(4, 7, 1, false, 9, middle));
    process_group(decoder, make_group(4, 7, 2, true, 10, last));
    require(slides.size() == 1 && displays == 1, "Repeated carousel emitted the same image again");
#if DAB_ENABLE_DIAGNOSTICS
    require(decoder.get_statistics().header_parses == 1, "Repeated SlideShow header must not be parsed again");
#endif

    decoder.reset();
    slides.clear();
    displays = 0;
    process_group(decoder, make_group(3, 7, 0, true, 1, header));
    process_group(decoder, make_group(4, 7, 0, false, 14, first));
    process_group(decoder, make_group(4, 7, 1, false, 15, middle));
    process_group(decoder, make_group(3, 7, 0, true, 2, header));
    process_group(decoder, make_group(4, 7, 2, true, 0, last));
    require(slides.size() == 1 && slides.back().data == image, "Repeated header discarded an in-progress image");

    decoder.reset();
    slides.clear();
    process_group(decoder, make_group(3, 7, 0, true, 1, header));
    process_group(decoder, make_group(4, 7, 0, false, 1, first));
    process_group(decoder, make_group(3, 8, 0, true, 2, header));
    process_group(decoder, make_group(4, 8, 1, false, 2, middle));
    process_group(decoder, make_group(4, 8, 2, true, 3, last));
    require(slides.empty(), "Segments from different TransportIds must not be combined");
    auto corrupted = make_group(4, 8, 0, false, 4, first);
    corrupted.back() ^= 1;
    process_group(decoder, corrupted);
    require(slides.empty(), "Corrupted segment must be rejected");
#if DAB_ENABLE_DIAGNOSTICS
    require(decoder.get_statistics().group_crc_errors == 1, "SlideShow diagnostics must count CRC errors");
#endif
    process_group(decoder, make_group(4, 8, 0, false, 5, first));
    require(slides.size() == 1 && slides.back().data == image, "A valid repetition must fill the missing segment");
}

void test_slideshow_cache() {
    const std::vector<uint8_t> image{0xFF, 0xD8, 0xFF};
    int displays = 0;
    SlideShowDecoder decoder([](const auto &) {
    },
        [&](const auto &slide) {
            require(slide.data == image, "Cached image data changed");
            displays++;
        });

    decoder.select_service(178352, 0x10BC, 0xD210);
    process_group(decoder, make_group(3, 7, 0, true, 1, make_header(image.size())));
    process_group(decoder, make_group(4, 7, 0, true, 1, image));
    require(displays == 1, "Initial image was not displayed");

    decoder.select_service(178352, 0x10BC, 0xD220);
    require(displays == 1, "Cache crossed service boundaries");
    decoder.select_service(178352, 0x10BD, 0xD210);
    require(displays == 1, "Cache crossed ensemble boundaries");
    decoder.select_service(174928, 0x10BC, 0xD210);
    require(displays == 1, "Cache crossed frequency boundaries");
    decoder.select_service(178352, 0x10BC, 0xD210);
    require(displays == 2, "Returning to a service did not restore its image");
#if DAB_ENABLE_DIAGNOSTICS
    require(decoder.get_statistics().cache_hit && decoder.get_statistics().first_image_received, "Cache restoration missing from diagnostics");
    require(decoder.get_statistics().objects == 0 && decoder.get_statistics().groups_received == 0, "Cache hit must not count as received broadcast data");
#endif

    // The next broadcast can replace the restored image normally.
    process_group(decoder, make_group(3, 7, 0, true, 2, make_header(image.size())));
    process_group(decoder, make_group(4, 7, 0, true, 2, image));
    require(displays == 3, "Fresh image was not received after a cache restoration");

    const int64_t timestamp = 1680000000;
    decoder.update_time(timestamp);
    decoder.select_service(178352, 0x10BC, 0xD230);
    process_group(decoder, make_group(3, 8, 0, true, 1, make_header(image.size(), timestamp + 120)));
    process_group(decoder, make_group(4, 8, 0, true, 1, image));
    require(displays == 4, "Valid expiring image was not displayed");
    decoder.reset();
    decoder.update_time(timestamp + 180);
    decoder.select_service(178352, 0x10BC, 0xD230);
    require(displays == 4, "Expired image was restored from cache");

    for (uint16_t service_id = 1; service_id <= 17; service_id++) {
        decoder.select_service(178352, 0x10BC, service_id);
        process_group(decoder, make_group(3, service_id, 0, true, 1, make_header(image.size())));
        process_group(decoder, make_group(4, service_id, 0, true, 1, image));
    }

    const int before_restore = displays;
    decoder.select_service(178352, 0x10BC, 1);
    require(displays == before_restore, "Cache did not evict its oldest service");
    decoder.select_service(178352, 0x10BC, 17);
    require(displays == before_restore + 1, "Cache evicted the newest service");
}

void test_slideshow_header_update() {
    const std::vector<uint8_t> image{0xFF, 0xD8, 0xFF};
    const int64_t timestamp = 1680000000;
    std::vector<SlideShowDecoder::Slide> displayed;
    SlideShowDecoder decoder([](const auto &) {
    },
        [&](const auto &slide) {
            displayed.push_back(slide);
        });

    decoder.update_time(timestamp);
    decoder.select_service(178352, 0x10BC, 0xD210);
    process_group(decoder, make_group(3, 7, 0, true, 1, make_header(image.size())));
    process_group(decoder, make_group(4, 7, 0, true, 1, image));

    auto header_update = make_header(0, timestamp + 120);
    header_update[5] = static_cast<uint8_t>((header_update[5] & 0x80) | 10);
    header_update[6] = 0;

    process_group(decoder, make_group(3, 8, 0, true, 2, header_update));
    require(displayed.size() == 2 && displayed.back().expire_time == timestamp + 120, "Header update did not apply expiry before display");
    process_group(decoder, make_group(3, 7, 0, true, 3, make_header(image.size())));
    process_group(decoder, make_group(4, 7, 0, true, 2, image));
    require(displayed.size() == 2, "Repeated original header retriggered a completed slide");
#if DAB_ENABLE_DIAGNOSTICS
    require(decoder.get_statistics().header_parses == 2, "Image and header update must each be parsed once");
#endif

    decoder.reset();
    decoder.update_time(timestamp + 180);
    decoder.select_service(178352, 0x10BC, 0xD210);
    require(displayed.size() == 2, "Repeated original header removed cached expiry");
}

}

int main() {
    try {
        test_pad_continuations();
        test_slideshow_carousel();
        test_slideshow_cache();
        test_slideshow_header_update();
        std::cout << "PAD, SlideShow carousel, cache and diagnostics tests passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
