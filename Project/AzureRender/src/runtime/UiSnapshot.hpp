#pragma once
#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace azurerender::ui_snapshot {
// One RGB triplet per four printable bytes. Fixed dimensions bound decode cost,
// avoid untrusted image codecs and keep the thumbnail inside the save transaction.
inline constexpr unsigned width = 192, height = 108;
inline constexpr std::string_view prefix = "rgb1:";
inline constexpr std::string_view alphabet =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

inline std::string encode(unsigned w, unsigned h, const std::uint8_t* rgba) {
    if (!w || !h || !rgba || w > 65536 || h > 65536)
        throw std::invalid_argument("Invalid UI preview extent");
    std::string result(prefix);
    result.reserve(result.size() + width * height * 4);
    // Preserve the center of the frame, including both sides on 16:9 outputs.
    const auto cropW = std::min(w, std::max(1u, h * width / height));
    const auto cropH = std::min(h, std::max(1u, w * height / width));
    for (unsigned y = 0; y < height; ++y) {
        for (unsigned x = 0; x < width; ++x) {
            unsigned r = 0, g = 0, b = 0;
            for (unsigned dy : {1u, 3u}) {
                const auto iy = (h - cropH) / 2 + ((4 * y + dy) * cropH) / (4 * height);
                for (unsigned dx : {1u, 3u}) {
                    const auto ix = (w - cropW) / 2 + ((4 * x + dx) * cropW) / (4 * width);
                    const auto* pixel = rgba + (std::size_t(iy) * w + ix) * 4;
                    r += pixel[0]; g += pixel[1]; b += pixel[2];
                }
            }
            const unsigned value = ((r / 4) << 16) | ((g / 4) << 8) | (b / 4);
            for (unsigned shift : {18u,12u,6u,0u}) result.push_back(alphabet[(value >> shift) & 63]);
        }
    }
    return result;
}

inline std::vector<std::uint8_t> decode(std::string_view source) {
    if (source.size() != prefix.size() + width * height * 4 || source.substr(0, prefix.size()) != prefix)
        return {};
    source.remove_prefix(prefix.size());
    std::vector<std::uint8_t> pixels(source.size());
    for (std::size_t i = 0; i < source.size(); i += 4) {
        std::uint32_t value = 0;
        for (unsigned j = 0; j < 4; ++j) {
            const auto code = alphabet.find(source[i + j]);
            if (code == std::string_view::npos) return {};
            value = (value << 6) | static_cast<unsigned>(code);
        }
        pixels[i] = static_cast<std::uint8_t>(value >> 16);
        pixels[i+1] = static_cast<std::uint8_t>(value >> 8);
        pixels[i+2] = static_cast<std::uint8_t>(value);
        pixels[i+3] = 255;
    }
    return pixels;
}
} // namespace azurerender::ui_snapshot
