#pragma once

#include "rhi/Rhi.hpp"

#include <memory>
#include <string>

namespace azurerender {
struct RenderReloadSettings;
class RenderReloadService;
class SubmissionRetirement;

// A feature owns the layout and descriptors. Each generation owns only a PSO.
// Destroy this object before destroying the borrowed layout or retirement queue.
class ComputeProgram final {
public:
    ComputeProgram(rhi::IRhi&, VkPipelineLayout, const std::vector<char>&, rhi::ShaderSpecialization = {});
    ~ComputeProgram();
    ComputeProgram(const ComputeProgram&) = delete;
    ComputeProgram& operator=(const ComputeProgram&) = delete;

    VkPipeline handle() const noexcept;
    const RenderReloadService* watch(RenderReloadSettings, const std::string& output, SubmissionRetirement&);
    void poll(std::uint64_t lastSubmitted);

private:
    struct Pipeline;
    struct Replacement;
    rhi::IRhi& backend_;
    const VkPipelineLayout layout_;
    const rhi::ShaderSpecialization constants_;
    std::uint64_t submitted_ = 0;
    std::unique_ptr<Pipeline> active_;
    std::unique_ptr<RenderReloadService> reload_;
};
} // namespace azurerender
