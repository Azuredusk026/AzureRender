#include "app/GpuTimingHistory.hpp"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>

namespace azurerender {
namespace {
const char* pathLabel(RenderSettings::RenderPath path) noexcept {
    switch (path) {
    case RenderSettings::RenderPath::Subpasses: return "subpasses";
    case RenderSettings::RenderPath::DynamicRendering: return "dynamic";
    default: return "traditional";
    }
}
} // namespace

void GpuTimingHistory::openReports(std::filesystem::path output) {
    csvPath_ = output.replace_extension(".csv");
    tracePath_ = output.replace_extension(".passes.jsonl");
    csv_.emplace(csvPath_);
}

std::optional<std::filesystem::path> GpuTimingHistory::finishReports() {
    if (!csv_) return std::nullopt;
    csv_->finish();
    const bool failed = csv_->failed();
    csv_.reset();
    tracePath_.clear();
    if (failed) return csvPath_;
    return std::nullopt;
}

const char* GpuTimingHistory::pathName(RenderSettings::RenderPath fallback) const noexcept {
    return mixedPaths_ ? "mixed" : pathLabel(measuredPath_.value_or(fallback));
}

void GpuTimingHistory::add(const ViewTimings& sample, bool measurePasses) {
    if (!sample.complete) return;
    auto& totals = totals_;
    ++totals.samples;
    totals.shadowTotalMs += sample.shadowMs;
    totals.sceneTotalMs += sample.sceneMs;
    totals.postProcessTotalMs += sample.postMs;
    totals.frameTotalMs += sample.frameMs;
    if (totals.frameSamplesMs.size() == 8192) totals.frameSamplesMs.pop_front();
    totals.frameSamplesMs.push_back(sample.frameMs);
    if (totals.samples == 1) {
        totals.frameMinMs = totals.frameMaxMs = sample.frameMs;
    } else {
        totals.frameMinMs = std::min(totals.frameMinMs, sample.frameMs);
        totals.frameMaxMs = std::max(totals.frameMaxMs, sample.frameMs);
    }
    const auto& tag = sample.submission;
    if (measuredPath_ && *measuredPath_ != tag.path) mixedPaths_ = true;
    measuredPath_ = tag.path;
    if (measurePasses && !sample.passes.empty()) recordPasses(sample);
    if (csv_) csv_->append(tag.frame, pathLabel(tag.path), sample.shadowMs, sample.sceneMs, sample.postMs, sample.frameMs);
}

void GpuTimingHistory::recordPasses(const ViewTimings& sample) {
    nlohmann::json entries;
    const bool trace = !tracePath_.empty();
    for (const auto& pass : sample.passes) {
        const double ms = pass.milliseconds;
        if (ms < 0) {
            if (trace) entries.push_back({{"name", pass.name}, {"available", false}});
            continue;
        }
        if (trace) entries.push_back({{"name", pass.name}, {"available", true}, {"milliseconds", ms}});
        const auto match = [&](const auto& row) { return row.name == pass.name; };
        auto found = std::find_if(passes_.begin(), passes_.end(), match);
        if (found == passes_.end()) {
            if (passes_.size() < 128) passes_.push_back({pass.name, 1, ms, ms, ms});
        } else {
            ++found->samples;
            found->totalMs += ms;
            found->minMs = std::min(found->minMs, ms);
            found->maxMs = std::max(found->maxMs, ms);
        }
    }
    if (!trace) return;
    std::ofstream output(tracePath_, std::ios::binary | (totals_.samples == 1 ? std::ios::trunc : std::ios::app));
    if (output) output << nlohmann::json{{"frame", totals_.samples}, {"passes", std::move(entries)}}.dump() << '\n';
}
} // namespace azurerender
