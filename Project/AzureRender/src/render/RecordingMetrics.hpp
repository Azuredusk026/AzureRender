#pragma once

#include <cstddef>

namespace azurerender {
// Value records can cross the view boundary after every worker has joined.
struct RecordingWorkload {
    std::size_t passes = 0;
    std::size_t chunks = 0;
    std::size_t largestPassChunks = 0;
};

struct ViewRecordingMetrics {
    double preparationMilliseconds = 0;
    double workerMilliseconds = 0;
    double executionMilliseconds = 0;
    double recordingMilliseconds = 0;
    std::size_t workerPasses = 0;
    std::size_t workerChunks = 0;
    RecordingWorkload eligible;
    double eligibleMicroseconds = 0;
    bool usedSecondary = false;
    bool usedExecutionBound = false;
};
} // namespace azurerender
