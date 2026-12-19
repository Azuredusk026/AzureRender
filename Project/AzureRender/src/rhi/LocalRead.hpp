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

struct LocalReadReport {
    LocalReadSample complete;
    std::uint64_t recorded = 0;
    std::array<std::uint64_t, 3> draws{};
    bool dynamicSupported = false;
    LocalReadPath active = LocalReadPath::Sampled;
};

}  // namespace azurerender::rhi
