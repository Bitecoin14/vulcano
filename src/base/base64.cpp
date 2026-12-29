// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Three bytes become four characters with 6 bits each. "=" fills up the end.
#include "base64.hpp"

#include "error.hpp"

#include <array>
#include <cstdint>

namespace cad {
namespace {
constexpr char kDigits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
}

std::string to_base64(const std::string &bytes) {
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < bytes.size(); i += 3) {
        const auto byte = [&](std::size_t k) { return i + k < bytes.size() ? static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[i + k])) : 0u; };
        const std::uint32_t v = byte(0) << 16 | byte(1) << 8 | byte(2);
        out += kDigits[v >> 18];
        out += kDigits[v >> 12 & 63];
        out += i + 1 < bytes.size() ? kDigits[v >> 6 & 63] : '=';
        out += i + 2 < bytes.size() ? kDigits[v & 63] : '=';
    }
    return out;
}

std::string from_base64(const std::string &text) {
    static const std::array<int, 256> values = [] {
        std::array<int, 256> v{};
        v.fill(-1);
        for (int i = 0; i < 64; ++i) v[static_cast<unsigned char>(kDigits[i])] = i;
        return v;
    }();
    std::size_t size = text.size();
    if (size % 4) throw Error("The Base64 text is cut short.");
    for (int i = 0; i < 2 && size > 0 && text[size - 1] == '='; ++i) --size;
    std::string out;
    out.reserve(size / 4 * 3 + 2);
    std::uint32_t bits = 0;
    int count = 0;
    for (std::size_t i = 0; i < size; ++i) {
        const int v = values[static_cast<unsigned char>(text[i])];
        if (v < 0) throw Error("The Base64 text contains a character that doesn't belong there.");
        bits = bits << 6 | static_cast<std::uint32_t>(v), count += 6;
        if (count >= 8) count -= 8, out += static_cast<char>(bits >> count & 255);
    }
    return out;
}

} // namespace cad
