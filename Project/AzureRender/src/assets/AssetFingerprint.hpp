#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace azurerender {
// Stable FNV-1a identifiers for capture metadata. Incremental input allows
// the same key to be computed for an in-memory document or a streamed file.
class AssetFingerprint final {
public:
    void append(std::string_view bytes) noexcept {
        for (const unsigned char byte : bytes) {
            value_ ^= byte;
            value_ *= 1099511628211ULL;
        }
    }

    [[nodiscard]] std::string hex() const {
        constexpr char digits[] = "0123456789abcdef";
        std::string text(16, '0');
        auto value = value_;
        for (auto it = text.rbegin(); it != text.rend(); ++it, value >>= 4U)
            *it = digits[value & 15U];
        return text;
    }

    [[nodiscard]] static std::string of(std::string_view bytes) {
        AssetFingerprint result;
        result.append(bytes);
        return result.hex();
    }

private:
    std::uint64_t value_ = 14695981039346656037ULL;
};
} // namespace azurerender
