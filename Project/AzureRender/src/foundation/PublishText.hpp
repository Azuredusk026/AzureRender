#pragma once

#include "foundation/NativeFilePath.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

namespace azurerender {
// Replace a complete text document on the destination filesystem. A private
// directory reserves the candidate for this writer, even across processes.
// The caller chooses a replaceable output and creates its parent directory.
inline void publishText(const std::filesystem::path& destination, std::string_view text) {
    namespace fs = std::filesystem;
    if (!destination.has_filename()) throw std::invalid_argument("Missing text output name");
    const auto target = nativeFilePath(destination);
    const auto parent = target.parent_path();
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    for (unsigned attempt = 0; attempt < 16; ++attempt) {
        const auto staging = parent / ("azure-" + std::to_string(stamp) + "-" +
                                       std::to_string(attempt) + ".publishing");
        const auto candidate = staging / "document";
        if (staging == target || !fs::create_directory(staging)) continue;
        std::error_code ignored;
        try {
            std::ofstream output(candidate);
            output << text;
            output.close();
            if (!output) throw std::runtime_error("Cannot write document at " + destination.u8string());
            fs::rename(candidate, target);
        } catch (...) {
            fs::remove(candidate, ignored);
            fs::remove(staging, ignored);
            throw;
        }
        fs::remove(staging, ignored);
        return;
    }
    throw std::runtime_error("Cannot reserve text output at " + destination.u8string());
}
} // namespace azurerender
