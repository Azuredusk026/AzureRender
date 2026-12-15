#include "render/scene_passes/SceneRadianceSelection.hpp"

#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/SurfaceRadianceCache.hpp"
#include "resources/BinaryFile.hpp"
#include <stdexcept>

namespace azurerender {
void SceneRadianceSelection::initialize(rhi::IRhi& backend, rhi::IGpuAllocator& allocator,
    SurfaceRadianceCache& cache, unsigned slots, VkExtent2D extent, VkFormat format,
    const rhi::RenderPassDesc* scene, const std::string& directory) {
    reset();
    if (!cache.selectionEnabled() || !slots) return;
    frames_.resize(slots);
    backend_ = &backend;
    allocator_ = &allocator;
    cache_ = &cache;
    extent_ = extent;
    constexpr auto maxBytes = 64ULL * 1024 * 1024;
    if (format != VK_FORMAT_D32_SFLOAT || !scene || scene->depthAttachment < 0 ||
        std::uint64_t(extent.width) * extent.height > maxBytes / 4 / slots) return;
    try {
        shaderPath_ = directory + "/predicate_draw_selection.comp.spv";
        auto depth = scene->attachments.at(scene->depthAttachment);
        depth.clear = false;
        depth.load = depth.store = true;
        depth.initialLayout = depth.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        rhi::RenderPassDesc pass;
        pass.attachments = {depth};
        pass.depthAttachment = 0;
        validation_ = backend.createRenderPass(pass);
        pass.attachments[0].clear = true;
        pass.attachments[0].load = false;
        pass.attachments[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        copy_ = backend.createRenderPass(pass);
        for (auto& frame : frames_) {
            frame.depth = allocator.createImage2D(extent.width, extent.height, format,
                VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
            frame.view = backend.createImageView(frame.depth.image, format, VK_IMAGE_ASPECT_DEPTH_BIT, 1);
            frame.framebuffer = backend.createFramebuffer({validation_, {frame.view}, extent.width, extent.height});
        }
    } catch (...) {
        reset();
        throw;
    }
}

void SceneRadianceSelection::reset() noexcept {
    for (auto& frame : frames_) {
        frame.selector.reset();
        if (frame.framebuffer) backend_->destroyFramebuffer(frame.framebuffer);
        if (frame.view) backend_->destroyImageView(frame.view);
        allocator_->destroyImage(frame.depth);
    }
    frames_.clear();
    if (copy_) backend_->destroyRenderPass(copy_);
    if (validation_) backend_->destroyRenderPass(validation_);
    copy_ = validation_ = VK_NULL_HANDLE;
    cache_ = nullptr;
    backend_ = nullptr;
    allocator_ = nullptr;
    fallback_.clear();
    shaderPath_.clear();
}

void SceneRadianceSelection::prepare(std::size_t slot, const rhi::GpuBuffer* source,
    std::uint32_t capacity, std::uint32_t count, const ScreenSpaceReflectionSettings& ssr,
    bool lighting, std::uint32_t isolation, std::uint32_t effect) {
    if (!cache_) return;
    auto& frame = frames_.at(slot);
    frame.ticket.reset();
    frame.recorded = false;
    const auto index = static_cast<unsigned>(slot);
    if (!validation_ || !source || isolation || effect || !screenSpaceReflectionActive(ssr, lighting, isolation, true)) {
        cache_->beginSelectionFrame(index);
        fallback_ = "view-or-snapshot-policy";
        return;
    }
    try {
        cache_->beginSelectionFrame(index, true, count);
        if (!frame.selector || frame.selector->fastOffset() != VkDeviceSize(capacity) * sizeof(VkDrawIndexedIndirectCommand))
            frame.selector = std::make_unique<GpuPredicateDrawSelection>(*backend_, capacity, 1, readBinaryFile(shaderPath_));
        frame.ticket = frame.selector->prepare(0, *source, cache_->selectionBuffer(index), count, true,
                                              GpuPredicateSpan{6, 1, 1, 2});
        const auto& out = frame.selector->output(0);
        frame.output = {out.buffer, out.size, frame.selector->fastOffset()};
        frame.source = source->buffer;
        frame.sourceSize = source->size;
        frame.generation = ++generation_;
        fallback_.clear();
    } catch (const std::exception& error) {
        frame.ticket.reset();
        cache_->beginSelectionFrame(index);
        fallback_ = error.what();
        RuntimeDiagnostics::instance().print("render", "Radiance selection fallback: " + fallback_);
    }
}

SceneRadianceSelection::Recording SceneRadianceSelection::bind(std::size_t slot, VkImage depth,
    VkImageView view, VkPipelineLayout layout, VkPipeline copy, VkPipeline commit,
    const std::vector<VkDescriptorSet>& sets, std::size_t setsPerSlot) {
    auto& frame = frames_.at(slot);
    if (!frame.ticket || frame.recorded || !setsPerSlot || slot >= sets.size() / setsPerSlot)
        throw std::logic_error("Invalid radiance selection recording");
    const auto first = slot * setsPerSlot;
    if (frame.boundDepth != view) {
        for (std::size_t i = 0; i < setsPerSlot; ++i)
            backend_->writeDescriptorImage({sets.at(first + i), 44, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                view, cache_->sampler(), VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL});
        frame.boundDepth = view;
    }
    return {slot, frame.generation, this, depth, layout, copy, commit, sets.at(first)};
}

const SceneRadianceSelection::Frame& SceneRadianceSelection::checked(const Recording& recording) const {
    const auto& frame = frames_.at(recording.slot);
    if (recording.owner != this || !frame.ticket || frame.recorded || frame.generation != recording.generation)
        throw std::logic_error("Radiance selection recording is stale or consumed");
    return frame;
}

rhi::RenderPassBeginDesc SceneRadianceSelection::validationDescription(const Recording& recording) const {
    return {validation_, checked(recording).framebuffer, extent_, {}};
}

void SceneRadianceSelection::recordDepthCopy(rhi::ICommandRecorder& commands, const Recording& recording) const {
    auto description = validationDescription(recording);
    constexpr auto stages = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    constexpr auto access = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    constexpr auto attachment = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    constexpr auto read = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    commands.imageBarrier({recording.sourceDepth, attachment, read, 1, stages, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        access, VK_ACCESS_SHADER_READ_BIT, VK_IMAGE_ASPECT_DEPTH_BIT});
    description.renderPass = copy_;
    VkClearValue clear{};
    clear.depthStencil = {1, 0};
    description.clearValues = {clear};
    commands.beginRenderPass(description);
    commands.setViewport(float(extent_.width), float(extent_.height));
    commands.setScissor(extent_);
    commands.bindPipeline(recording.copy);
    commands.bindDescriptorSet(recording.layout, recording.set);
    commands.draw(3);
    commands.endRenderPass();
    commands.imageBarrier({recording.sourceDepth, read, attachment, 1, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        stages, VK_ACCESS_SHADER_READ_BIT, access, VK_IMAGE_ASPECT_DEPTH_BIT});
    const auto& flag = cache_->selectionBuffer(static_cast<unsigned>(recording.slot));
    commands.bufferBarrier({flag.buffer, 0, 4, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT});
}

void SceneRadianceSelection::record(rhi::ICommandRecorder& commands, const Recording& recording) {
    const auto& frame = checked(recording);
    frames_[recording.slot].recorded = true;
    const auto index = static_cast<unsigned>(recording.slot);
    const auto& flag = cache_->selectionBuffer(index);
    constexpr auto compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    commands.bufferBarrier({flag.buffer, 0, flag.size, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, compute,
        VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT});
    commands.bufferBarrier({frame.source, 0, frame.sourceSize, compute, compute,
        VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT});
    frame.selector->record(commands, *frame.ticket);
    commands.bufferBarrier({flag.buffer, 0, flag.size, compute, compute,
        VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_SHADER_WRITE_BIT});
    commands.bindComputePipeline(recording.commit);
    commands.bindComputeDescriptorSet(recording.layout, recording.set);
    commands.dispatch(1, 1, 1);
    cache_->recordSelectionReady(commands, index);
    commands.bufferBarrier({frame.output.buffer, 0, frame.output.size, compute, VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT,
        VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_INDIRECT_COMMAND_READ_BIT});
}
} // namespace azurerender
