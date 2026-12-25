// Small base64 + percent-decoding helpers. Kept header-only: the download protocol needs base64 for
// the `jsonvalue` parameter, and the POSIX settings store needs it too, without either pulling in a
// dependency.

#pragma once

#include <cstdint>
#include <string>

namespace ph {

namespace detail {
constexpr const char* kBase64Alphabet =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
}

inline std::string base64_encode(const std::string& bytes)
{
    std::string out;
    int         value = 0;
    int         bits  = -6;
    for (const unsigned char c : bytes) {
        value = (value << 8) + c;
        bits += 8;
        while (bits >= 0) {
            out += detail::kBase64Alphabet[(value >> bits) & 0x3F];
            bits -= 6;
        }
    }
    if (bits > -6)
        out += detail::kBase64Alphabet[((value << 8) >> (bits + 8)) & 0x3F];
    while (out.size() % 4 != 0)
        out += '=';
    return out;
}

// Accepts standard base64 with or without padding; base64url characters are tolerated because the
// value arrives from a browser link.
inline std::string base64_decode(const std::string& text)
{
    std::string out;
    int         value = 0;
    int         bits  = -8;
    for (const unsigned char c : text) {
        if (c == '=')
            break;
        int index = -1;
        if (c == '-')
            index = 62;
        else if (c == '_')
            index = 63;
        else {
            for (int i = 0; i < 64; ++i) {
                if (detail::kBase64Alphabet[i] == static_cast<char>(c)) {
                    index = i;
                    break;
                }
            }
        }
        if (index < 0)
            continue; // whitespace and stray characters are skipped, not fatal
        value = (value << 6) + index;
        bits += 6;
        if (bits >= 0) {
            out += static_cast<char>((value >> bits) & 0xFF);
            bits -= 8;
        }
    }
    return out;
}

inline int hex_value(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

inline std::string url_decode(const std::string& text)
{
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%' && i + 2 < text.size()) {
            const int high = hex_value(text[i + 1]);
            const int low  = hex_value(text[i + 2]);
            if (high >= 0 && low >= 0) {
                out += static_cast<char>((high << 4) | low);
                i += 2;
                continue;
            }
        }
        if (text[i] == '+') {
            out += ' ';
            continue;
        }
        out += text[i];
    }
    return out;
}

} // namespace ph
