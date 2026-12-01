#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <string_view>
#include <utility>

namespace azurerender {

class GpuTimingCsv {
public:
    explicit GpuTimingCsv(std::filesystem::path path) : path_(std::move(path)) {}

    [[nodiscard]] bool enabled() const { return !path_.empty() && !failed_; }
    [[nodiscard]] bool failed() const { return failed_; }

    void append(std::uint64_t frame, std::string_view renderPath, double shadowMs,
                double sceneMs, double postProcessMs, double frameMs) {
        if (!enabled()) return;
        if (!output_.is_open()) {
            output_.open(path_, std::ios::binary | std::ios::trunc);
            if (!output_) {
                failed_ = true;
                return;
            }
            output_ << "frame,renderPath,shadowMs,sceneMs,postProcessMs,frameMs\n"
                    << std::fixed << std::setprecision(6);
        }
        output_ << frame << ',' << renderPath << ',' << shadowMs << ',' << sceneMs
                << ',' << postProcessMs << ',' << frameMs << '\n';
        // Publish an initial row and regularly refresh the append-only live reader.
        if (frame == 1 || frame % kFlushInterval == 0) output_.flush();
        failed_ = !output_;
    }

    void finish() {
        if (output_.is_open()) {
            output_.close();
            failed_ = failed_ || !output_;
        }
        path_.clear();
    }

private:
    static constexpr std::uint64_t kFlushInterval = 16;
    std::filesystem::path path_;
    std::ofstream output_;
    bool failed_ = false;
};

} // namespace azurerender
