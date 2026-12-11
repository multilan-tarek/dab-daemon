#include "../src/helper/dbus_text.h"

#include <codecvt>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <locale>
#include <stdexcept>

namespace {
void require(const bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

std::string encode_scalar(const uint32_t value) {
    std::string output;

    if (value < 0x80) {
        output += static_cast<char>(value);
    } else if (value < 0x800) {
        output += static_cast<char>(0xC0 | (value >> 6));
        output += static_cast<char>(0x80 | (value & 63));
    } else if (value < 0x10000) {
        output += static_cast<char>(0xE0 | (value >> 12));
        output += static_cast<char>(0x80 | ((value >> 6) & 63));
        output += static_cast<char>(0x80 | (value & 63));
    } else {
        output += static_cast<char>(0xF0 | (value >> 18));
        output += static_cast<char>(0x80 | ((value >> 12) & 63));
        output += static_cast<char>(0x80 | ((value >> 6) & 63));
        output += static_cast<char>(0x80 | (value & 63));
    }

    return output;
}
}

int main() {
    try {
        const std::string replacement = "\xEF\xBF\xBD";
        require(make_dbus_text("").empty(), "Empty text changed");
        require(make_dbus_text(std::string(1, '\0')) == replacement, "NUL was exported");
        const std::string valid = "Im Gespr\xC3\xA4"
                                  "ch";
        require(make_dbus_text(valid) == valid, "Valid German UTF-8 changed");
        const std::string observed = "Im Gespr\xFF\xFF\xFF\xC3\xFF\xFF\xFF\xA4"
                                     "ch";
        std::string expected = "Im Gespr";

        for (unsigned index = 0; index < 8; index++) {
            expected += replacement;
        }

        expected += "ch";
        require(make_dbus_text(observed) == expected, "Observed broadcast bytes were not bounded at export");
        unsigned scalars = 0;

        for (uint32_t value = 1; value <= 0x10FFFF; value++) {
            if (value >= 0xD800 && value <= 0xDFFF) {
                continue;
            }

            const auto text = encode_scalar(value);
            require(make_dbus_text(text) == text, "Valid Unicode scalar changed");
            scalars++;
        }

        std::wstring_convert<std::codecvt_utf8<char32_t>, char32_t> converter;
        uint32_t random = 0x3c214b79;
        unsigned malformed_cases = 0;

        for (unsigned length = 0; length < 128; length++) {
            for (unsigned trial = 0; trial < 64; trial++) {
                std::string input;

                for (unsigned index = 0; index < length; index++) {
                    random ^= random << 13;
                    random ^= random >> 17;
                    random ^= random << 5;
                    input += static_cast<char>(random);
                }

                const auto saved = input;
                const auto output = make_dbus_text(input);
                require(input == saved, "Raw internal bytes changed");
                require(output.find('\0') == std::string::npos, "Output contains NUL");
                const auto unicode = converter.from_bytes(output);
                require(converter.converted() == output.size(), "Output has a truncated UTF-8 sequence");
                require(make_dbus_text(output) == output, "Export conversion is not idempotent");
                malformed_cases++;
            }
        }

        std::printf("DBUS_TEXT_PASS scalars=%u random_cases=%u observed_name=exact\n", scalars, malformed_cases);
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
