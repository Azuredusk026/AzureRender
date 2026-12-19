#pragma once

#include <array>
#include <cstdint>

namespace azurerender::rhi {

// Data returned only when the corresponding in-flight slot has retired.
enum class LocalReadPath : std::uint32_t { Sampled, Subpass, Dynamic };

struct LocalReadSample {
    LocalReadPath path = LocalReadPath::Sampled;
    std::uint64_t serial = 0;
    double gpuMs = 0;
    double cpuMs = 0;
    std::uint32_t width = 0, height = 0;
    bool hasTimestamp = false;
};

// A separately retired top-of-frame to end-of-UI timestamp pair.
// The host associates it with the local workload recorded in that submission.
struct LocalReadFrameTiming {
    std::uint64_t serial = 0;
    LocalReadPath path = LocalReadPath::Sampled;
    double gpuMs = 0;
};

struct LocalReadReport {
    LocalReadSample complete;
    LocalReadFrameTiming frame;
    std::uint64_t recorded = 0;
    std::array<std::uint64_t, 3> draws{};
    bool dynamicSupported = false;
    LocalReadPath active = LocalReadPath::Sampled;
};

}  // namespace azurerender::rhi
