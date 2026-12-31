#include "render/reload/ComputeProgram.hpp"
#include "render/ComputePass.hpp"
#include "render/SubmissionRetirement.hpp"
#include "render/reload/RenderReloadService.hpp"
#include "resources/BinaryFile.hpp"

namespace azurerender {
struct ComputeProgram::Pipeline {
    rhi::IRhi& backend;
    VkPipeline handle;

    Pipeline(ComputeProgram& owner, const std::vector<char>& code)
        : backend(owner.backend_), handle(createComputePipelineFromCode(backend, owner.layout_, code, owner.constants_)) {}
    ~Pipeline() { backend.destroyPipeline(handle); }
};

struct ComputeProgram::Replacement final : StagedRenderReload {
    ComputeProgram& target;
    SubmissionRetirement& queue;
    std::unique_ptr<Pipeline> next;

    Replacement(ComputeProgram& owner, SubmissionRetirement& retired, const std::vector<char>& code)
        : target(owner), queue(retired), next(std::make_unique<Pipeline>(owner, code)) {}
    void publish() override {
        queue.replace(target.active_, std::move(next), target.submitted_);
    }
};

ComputeProgram::ComputeProgram(rhi::IRhi& backend, VkPipelineLayout layout, const std::vector<char>& code,
                               rhi::ShaderSpecialization constants)
    : backend_(backend), layout_(layout), constants_(std::move(constants)), active_(std::make_unique<Pipeline>(*this, code)) {}
ComputeProgram::~ComputeProgram() = default;
VkPipeline ComputeProgram::handle() const noexcept { return active_->handle; }

const RenderReloadService* ComputeProgram::watch(RenderReloadSettings settings, const std::string& output,
                                                 SubmissionRetirement& retired) {
    if (settings.catalog.empty()) {
        reload_.reset();
        return nullptr;
    }
    settings.outputs = {output};
    settings.materials.clear();
    reload_ = std::make_unique<RenderReloadService>(std::move(settings),
        [this, output, &retired](const RenderReloadBatch& batch) {
            return std::make_unique<Replacement>(*this, retired, readBinaryFile((batch.directory / output).u8string()));
        });
    return reload_.get();
}

void ComputeProgram::poll(std::uint64_t lastSubmitted) {
    submitted_ = lastSubmitted;
    if (reload_) reload_->poll();
}
} // namespace azurerender
