#pragma once

#include "runtime/ResourceFrameTrace.hpp"

namespace azurerender {
class GameUiRenderer;
class LevelSession;
struct CpuFrameCost;
namespace rhi { class IGpuAllocator; }

namespace capture {
// Sample on level changes and at the existing periodic interval. Borrow
// runtime services only while assembling a row. The trace owns its data.
class FrameResources final {
public:
    void observe(std::uint64_t frame, std::uint64_t revision, CpuFrameCost cost,
                 const std::vector<double>* physics, const rhi::IGpuAllocator& allocator,
                 const LevelSession* levels, const GameUiRenderer* ui);
    const ResourceFrameTrace& trace() const noexcept { return samples_; }

private:
    ResourceFrameTrace samples_;
    std::uint64_t revision_ = 0;
};
} // namespace capture
} // namespace azurerender
