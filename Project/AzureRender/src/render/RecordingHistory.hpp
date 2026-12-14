#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace azurerender {

enum class RecordingMode { Automatic, Serial, Secondary };

struct RecordingKey {
    const void* pools;
    const void* resources;
    std::size_t signature, scenePasses, chunks;
    std::uint32_t graphics, compute;
    bool timestamps;
    bool operator==(const RecordingKey& other) const noexcept {
        return pools == other.pools && resources == other.resources && signature == other.signature
            && scenePasses == other.scenePasses && chunks == other.chunks && graphics == other.graphics
            && compute == other.compute && timestamps == other.timestamps;
    }
};

// Owner-thread state only. Keep no graph, callbacks or reusable Vulkan handles.
class RecordingHistory {
public:
    // Cheap frames never carry a parallel decision forward. The wall time
    // of all graph callbacks bounds the cost of the eligible subset.
    bool useExecutionBound(RecordingMode mode, std::uint64_t submission) const noexcept {
        return mode == RecordingMode::Automatic && submission && submission == submission_ + 1 && light_;
    }
    void finishBound(std::uint64_t submission, double executionUs) noexcept {
        *this = {};
        submission_ = submission;
        light_ = executionUs < minimumUs;
    }
    bool begin(RecordingMode mode, const RecordingKey& key, std::uint64_t submission) noexcept {
        if (mode != RecordingMode::Automatic || !submission || key.chunks < 2) {
            *this = {};
            return mode == RecordingMode::Secondary && key.chunks != 0;
        }
        if (!(key_ == key) || submission != submission_ + 1) *this = {};
        key_ = key;
        submission_ = submission;
        light_ = false;
        secondary_ = wins_ || streak_ == 3;
        return secondary_;
    }
    // Times are callback wall time on the primary path, and setup, joined
    // recording and ordered secondary execution on the parallel path.
    void finish(double microseconds, double longestUnsplit) noexcept {
        if (!submission_) return;
        if (cooldown_) { --cooldown_; return; }
        const double floor = minimumUs + 5.0 * static_cast<double>(key_.chunks);
        if (!secondary_) {
            if (microseconds < floor || microseconds - longestUnsplit < floor / 3) {
                light_ = microseconds < minimumUs;
                streak_ = 0;
                return;
            }
            baseline_ = streak_ ? std::min(baseline_, microseconds) : microseconds;
            ++streak_;
            return;
        }
        streak_ = 0;
        if (microseconds < baseline_ * (wins_ ? 0.95 : 0.85)) {
            // Bound how long a drop in work can remain hidden by parallelism.
            if (++wins_ >= 24) wins_ = 0;
            losses_ = 0;
        } else if (!wins_ || ++losses_ >= 2) {
            wins_ = losses_ = 0;
            cooldown_ = 60;
        }
    }
private:
    static constexpr double minimumUs = 1000.0;
    bool light_ = false;
    RecordingKey key_{};
    std::uint64_t submission_ = 0;
    unsigned streak_ = 0, wins_ = 0, losses_ = 0, cooldown_ = 0;
    double baseline_ = 0;
    bool secondary_ = false;
};

} // namespace azurerender
