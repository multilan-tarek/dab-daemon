#include "dbus_text.h"

#include <cstdint>

namespace {
size_t character_size(const std::string_view text, const size_t offset) {
    const auto first = static_cast<uint8_t>(text[offset]);

    if (first < 0x80) {
        return first == 0 ? 0 : 1;
    }

    const size_t count = first >= 0xC2 && first <= 0xDF ? 2 : first >= 0xE0 && first <= 0xEF ? 3
        : first >= 0xF0 && first <= 0xF4                                                     ? 4
                                                                                             : 0;

    if (count == 0 || count > text.size() - offset) {
        return 0;
    }

    uint32_t codepoint = first & (0x7F >> count);

    for (size_t index = 1; index < count; index++) {
        const auto next = static_cast<uint8_t>(text[offset + index]);

        if ((next & 0xC0) != 0x80) {
            return 0;
        }

        codepoint = (codepoint << 6) | (next & 0x3F);
    }

    if ((count == 3 && codepoint < 0x800) || (count == 4 && codepoint < 0x10000) ||
        (codepoint >= 0xD800 && codepoint <= 0xDFFF) || codepoint > 0x10FFFF) {
        return 0;
    }

    return count;
}
}

std::string make_dbus_text(const std::string_view input) {
    size_t offset = 0;

    while (offset < input.size()) {
        const size_t count = character_size(input, offset);

        if (count == 0) {
            break;
        }

        offset += count;
    }

    if (offset == input.size()) {
        return std::string(input);
    }

    std::string result;
    result.reserve(input.size());
    result.append(input.substr(0, offset));

    while (offset < input.size()) {
        const size_t count = character_size(input, offset);

        if (count == 0) {
            result += "\xEF\xBF\xBD";
            offset++;
        } else {
            result.append(input.substr(offset, count));
            offset += count;
        }
    }

    return result;
}
