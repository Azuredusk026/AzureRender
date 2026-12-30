#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <vector>

namespace azurerender {

struct LinearHalfImage {
    std::uint32_t width, height;
    std::vector<std::uint16_t> rgba;
};

// Decode native RGB(A) half EXRs directly into upload storage. Other
// encodings retain the precision and validation of the general image codec.
std::optional<LinearHalfImage> decodeNativeHalfExr(const std::filesystem::path& path);

} // namespace azurerender
