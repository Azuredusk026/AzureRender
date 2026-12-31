#pragma once

#include "app/GpuTimingCsv.hpp"
#include "render/ViewTimestamps.hpp"

#include <cstdint>
#include <deque>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace azurerender {

class GpuTimingHistory final {
public:
    struct Totals {
        std::uint64_t samples = 0;
        double shadowTotalMs = 0, sceneTotalMs = 0, postProcessTotalMs = 0, frameTotalMs = 0;
        double frameMinMs = 0, frameMaxMs = 0;
        std::deque<double> frameSamplesMs;
    };
    struct Pass {
        std::string name;
        std::uint64_t samples;
        double totalMs, minMs, maxMs;
    };

    void openReports(std::filesystem::path output);
    std::optional<std::filesystem::path> finishReports();
    void add(const ViewTimings& sample, bool measurePasses);
    const Totals& totals() const noexcept { return totals_; }
    const std::vector<Pass>& passes() const noexcept { return passes_; }
    const char* pathName(RenderSettings::RenderPath fallback) const noexcept;

private:
    void recordPasses(const ViewTimings& sample);
    Totals totals_;
    std::vector<Pass> passes_;
    std::optional<RenderSettings::RenderPath> measuredPath_;
    bool mixedPaths_ = false;
    std::filesystem::path csvPath_, tracePath_;
    std::optional<GpuTimingCsv> csv_;
};
} // namespace azurerender
