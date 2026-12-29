#include "render/scene_passes/SceneOcclusionPass.hpp"
#include "assets/MaterialOrigin.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/MaterialPipelinePolicy.hpp"
#include "resources/BinaryFile.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
namespace azurerender {
namespace {
class Guard {
    bool& value_;

  public:
    explicit Guard(bool& value) : value_(value) {
        if (value_) throw std::logic_error("Occlusion operation in progress");
        value_ = true;
    }
    Guard(const Guard&) = delete;
    ~Guard() { value_ = false; }
};
} // namespace
void SceneOcclusionPass::configure(rhi::IRhi& backend, rhi::IGpuAllocator& allocator, const Setup& setup) {
    Guard hold(busy_);
    if (backend_ || !setup.slots) throw std::logic_error("Invalid occlusion configuration");
    auto description = setup.description;
    if (description && description->depthAttachment >= 0 &&
        description->attachments.at(description->depthAttachment).clearStencil)
        description.reset();
    const auto extent = setup.extent;
    bool supported = description && setup.compute && setup.culling && setup.depth &&
                     setup.samples == VK_SAMPLE_COUNT_1_BIT && extent.width && extent.height &&
                     extent.width <= 8192 && extent.height <= 8192;
    if (supported) {
        std::uint64_t pixels = 0;
        for (unsigned w = extent.width, h = extent.height;;
             w = std::max(1U, w / 2), h = std::max(1U, h / 2)) {
            pixels += std::uint64_t(w) * h;
            if (w <= 1 && h <= 1) break;
        }
        supported = pixels * 4 * setup.slots <= 96ULL * 1024 * 1024 &&
                    backend.supportsSampledImage(setup.format, false);
    }
    frames_.resize(setup.slots);
    description_ = std::move(description);
    extent_ = extent;
    backend_ = &backend;
    allocator_ = &allocator;
    allowed_ = supported;
}
void SceneOcclusionPass::reset() noexcept {
    if (busy_) return;
    Guard hold(busy_);
    for (auto& frame : frames_) {
        frame.ticket.reset();
        frame.commands.reset();
        frame.pyramid.reset();
        allocator_->destroyBuffer(frame.source);
    }
    frames_.clear();
    split_.reset();
    description_.reset();
    meshes_.clear();
    fallback_.clear();
    backend_ = nullptr;
    allocator_ = nullptr;
    allowed_ = false;
    extent_ = {};
}
void SceneOcclusionPass::prepare(std::size_t slot, bool allowed, const std::string& shaders,
                                 const Candidates& input) {
    Guard hold(busy_);
    auto& frame = frames_.at(slot);
    frame.ticket.reset();
    frame.generation = ++generation_;
    frame.bound = frame.reduced = frame.consumed = frame.resumed = false;
    frame.lastZeroCommands = frame.commands ? frame.commands->retiredZeroCommandCount(0) : 0;
    auto& offsets = frame.mapping.offsets;
    auto& slots = frame.mapping.slots;
    offsets.clear();
    slots.clear();
    if (!allowed_ || !allowed) {
        fallback_ = "view-or-edit-policy";
        return;
    }
    if (!frame.failure.empty()) {
        fallback_ = frame.failure;
        return;
    }
    if (input.meshCount != input.bindPoses.size() || input.clip.size() < input.instances.size())
        throw std::invalid_argument("Incomplete occlusion input");
    for (auto& bind : input.bindPoses)
        if (!bind) throw std::invalid_argument("Missing occlusion bind pose");

    if (meshes_.size() != input.meshCount) {
        std::vector<bool> validMeshes(input.meshCount, false);
        const auto identity = scene::identityMatrix();
        for (std::size_t key = 0; key < input.meshCount; ++key) {
            const auto& mesh = input.mesh(key);
            bool valid = !mesh.hasSkin && mesh.morphRanges.empty();
            const auto& matrices = input.bindPoses.at(key)->jointMatrices;
            for (const auto& matrix : matrices)
                valid &= matrix == identity;
            for (const auto& vertex : mesh.vertices) {
                unsigned active = 0;
                for (unsigned i = 0; i < 4; ++i)
                    if (vertex.weights[i] != 0) {
                        ++active;
                        valid &= vertex.weights[i] == 1.F && vertex.joints[i] < matrices.size();
                    }
                valid &= active == 1;
            }
            validMeshes[key] = valid;
        }
        meshes_ = std::move(validMeshes);
    }
    std::vector<bool> visible(input.instances.size(), false);
    for (const auto* instance : input.visible) {
        if (!instance) throw std::invalid_argument("Null visible instance");
        visible.at(instance->sourceIndex) = true;
    }
    std::vector<GpuOcclusionBounds> bounds;
    std::vector<VkDrawIndexedIndirectCommand> sources;
    for (const auto& instance : input.instances) {
        if (instance.sourceIndex != offsets.size() || instance.meshKey >= input.meshCount)
            throw std::invalid_argument("Invalid occlusion instance");
        const auto& mesh = input.mesh(instance.meshKey);
        offsets.push_back(slots.size());
        const auto& pose = input.pose(instance.sourceIndex);
        const bool candidate = visible.at(instance.sourceIndex) && meshes_.at(instance.meshKey) &&
                               &pose.pose == input.bindPoses.at(instance.meshKey).get() &&
                               pose.morph[0] == 0 && pose.morph[1] == 0;
        for (const auto& primitive : mesh.primitives) {
            const auto& material = mesh.materials.at(primitive.materialIndex);
            slots.push_back(UINT32_MAX);
            if (!candidate || !ordinaryOpaqueMaterial(material) || materialOriginNode(material) ||
                (material.showcasePlatform > .5F && !input.platform) ||
                primitive.nodeIndex >= pose.pose.nodeWorldOpacities.size() ||
                pose.pose.nodeWorldOpacities[primitive.nodeIndex] != 1.F)
                continue;
            GpuOcclusionBounds box;
            box.clipFromLocal = input.clip.at(instance.sourceIndex);
            for (unsigned a = 0; a < 3; ++a) {
                const float margin =
                    32.F * std::numeric_limits<float>::epsilon() *
                    (std::max(std::abs(mesh.boundsMin[a]), std::abs(mesh.boundsMax[a])) + 1.F);
                box.minimum[a] = mesh.boundsMin[a] - margin;
                box.maximum[a] = mesh.boundsMax[a] + margin;
            }
            slots.back() = static_cast<std::uint32_t>(sources.size());
            bounds.push_back(box);
            sources.push_back({primitive.indexCount, 1, primitive.firstIndex, 0, instance.sourceIndex});
        }
    }
    // Every prepared command must belong to a fully qualified recording run.
    // Mixed-pose or mixed-opacity spans retain their original instanced draw.
    std::vector<bool> used(sources.size(), false);
    for (const auto& span : input.spans) {
        if (!span.instanceCount || span.meshKey >= input.meshCount || span.end() > input.instances.size())
            throw std::invalid_argument("Invalid occlusion span");
        for (std::uint32_t i = 0; i < span.instanceCount; ++i)
            if (input.instances[span.firstInstance + i].meshKey != span.meshKey)
                throw std::invalid_argument("Occlusion span crosses meshes");
        const auto& mesh = input.mesh(span.meshKey);
        for (std::size_t primitive = 0; primitive < mesh.primitives.size(); ++primitive) {
            if (!frame.mapping.complete(span.firstInstance, span.instanceCount, primitive)) continue;
            for (std::uint32_t i = 0; i < span.instanceCount; ++i)
                used[frame.mapping.slot(span.firstInstance + i, primitive)] = true;
        }
    }
    std::vector<std::uint32_t> remap(sources.size(), UINT32_MAX);
    std::size_t kept = 0;
    for (std::size_t i = 0; i < sources.size(); ++i)
        if (used[i]) {
            remap[i] = static_cast<std::uint32_t>(kept);
            sources[kept] = sources[i];
            bounds[kept] = bounds[i];
            ++kept;
        }
    sources.resize(kept);
    bounds.resize(kept);
    for (auto& index : slots)
        if (index != UINT32_MAX) index = remap[index];
    if (sources.size() < 256 || sources.size() > 65536) {
        fallback_ = "static-work-range";
        return;
    }
    try {
        if (!split_) split_ = std::make_unique<DepthPrepassSplit>(*backend_, *description_);
        if (!frame.pyramid) {
            unsigned levels = 1;
            for (auto side = std::max(extent_.width, extent_.height); side > 1; side /= 2)
                ++levels;
            frame.pyramid = std::make_unique<DepthPyramidGpu>(
                *backend_, extent_, levels, 1, readBinaryFile(shaders + "/depth_pyramid.comp.spv"));
        }
        if (sources.size() > frame.capacity) {
            std::uint32_t capacity = 256;
            while (capacity < sources.size())
                capacity *= 2;
            auto commands = std::make_unique<GpuConservativeOcclusion>(
                *backend_, capacity, 1, readBinaryFile(shaders + "/conservative_occlusion.comp.spv"));
            auto source = allocator_->createBuffer(VkDeviceSize(capacity) * sizeof(VkDrawIndexedIndirectCommand),
                                                   VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
            if (!source.mapped) {
                allocator_->destroyBuffer(source);
                throw std::runtime_error("Occlusion source is not mapped");
            }
            frame.commands = std::move(commands);
            allocator_->destroyBuffer(frame.source);
            frame.source = source;
            frame.capacity = capacity;
        }
        const auto sourceBytes = sources.size() * sizeof(VkDrawIndexedIndirectCommand);
        std::memcpy(frame.source.mapped, sources.data(), sourceBytes);
        allocator_->flush(frame.source, 0, sourceBytes);
        frame.ticket = frame.commands->prepare(0, frame.source, bounds, frame.pyramid->output(0),
                                               {0, 0, float(extent_.width), float(extent_.height), 0, 1});
        fallback_.clear();
    } catch (const std::exception& error) {
        frame.failure = error.what();
        fallback_ = frame.failure;
        RuntimeDiagnostics::instance().print("render", "Conservative occlusion fallback: " + frame.failure);
    }
}
bool SceneOcclusionPass::active(std::size_t slot, const Attachments& a) const {
    if (a.singlePass || !split_ || !prepared(slot) || !a.enabled || a.samples != VK_SAMPLE_COUNT_1_BIT ||
        a.description != description_.get() || !a.framebuffer || !a.depth || !a.view)
        return false;
    const auto count = description_->attachments.size() - 1;
    if (count > a.colors.size()) return false;
    for (std::size_t i = 0; i < count; ++i)
        if (!a.colors[i]) return false;
    return a.extent.width == extent_.width && a.extent.height == extent_.height;
}
SceneOcclusionPass::Output SceneOcclusionPass::output(std::size_t slot) const {
    if (!prepared(slot)) return {};
    const auto& frame = frames_[slot];
    return {&frame.commands->output(0), frame.capacity, frame.ticket->count};
}
IndirectCommandMap SceneOcclusionPass::takeMapping(std::size_t slot) {
    auto& f = frames_.at(slot);
    if (!f.ticket || f.mapping.slots.empty()) throw std::logic_error("Missing occlusion mapping");
    return std::exchange(f.mapping, {});
}
rhi::RenderPassBeginDesc SceneOcclusionPass::depthPass(rhi::RenderPassBeginDesc result) const {
    if (!split_) throw std::logic_error("Missing depth split");
    result.renderPass = split_->depthPass();
    return result;
}
SceneOcclusionPass::Recording SceneOcclusionPass::bind(std::size_t slot) {
    Guard hold(busy_);
    auto& frame = frames_.at(slot);
    if (!frame.ticket || frame.bound) throw std::logic_error("Occlusion slot unavailable");
    frame.bound = true;
    return {this, slot, frame.generation};
}
const SceneOcclusionPass::Frame& SceneOcclusionPass::checked(const Recording& recording) const {
    if (recording.owner != this || !prepared(recording.slot))
        throw std::logic_error("Invalid occlusion owner or slot");
    const auto& f = frames_[recording.slot];
    if (!f.bound || f.generation != recording.generation) throw std::logic_error("Stale occlusion recording");
    return f;
}
const rhi::GpuBuffer& SceneOcclusionPass::source(const Recording& recording) const {
    return checked(recording).source;
}
void SceneOcclusionPass::hierarchy(rhi::ICommandRecorder& commands, const Recording& recording,
                                   VkImageView view) {
    Guard hold(busy_);
    reduceImpl(commands, recording, view);
}
void SceneOcclusionPass::reduceImpl(rhi::ICommandRecorder& commands, const Recording& recording,
                                    VkImageView view) {
    const auto& frame = checked(recording);
    if (frame.reduced) throw std::logic_error("Depth hierarchy already recorded");
    frame.pyramid->record(commands, 0, view, DepthReduction::Maximum, {},
                          VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    frames_[recording.slot].reduced = true;
}
void SceneOcclusionPass::cull(rhi::ICommandRecorder& commands, const Recording& recording) {
    Guard hold(busy_);
    cullImpl(commands, recording);
}
void SceneOcclusionPass::cullImpl(rhi::ICommandRecorder& commands, const Recording& recording) {
    const auto& frame = checked(recording);
    if (!frame.reduced || frame.consumed) throw std::logic_error("Occlusion ticket unavailable");
    frame.commands->record(commands, *frame.ticket);
    frames_[recording.slot].consumed = true;
}
void SceneOcclusionPass::resume(rhi::ICommandRecorder& commands, const Recording& recording, VkImage depth,
                                const std::array<VkImage, 3>& images) {
    Guard hold(busy_);
    resumeImpl(commands, recording, depth, images);
}
void SceneOcclusionPass::resumeImpl(rhi::ICommandRecorder& commands, const Recording& recording,
                                    VkImage depth, const std::array<VkImage, 3>& images) {
    const auto& frame = checked(recording);
    const auto count = description_->attachments.size() - 1;
    if (!frame.consumed || frame.resumed || count > images.size())
        throw std::logic_error("Occlusion color pass unavailable");
    split_->beforeColor(commands, depth, std::vector<VkImage>(images.begin(), images.begin() + count));
    frames_[recording.slot].resumed = true;
}
void SceneOcclusionPass::recordAfterDepth(rhi::ICommandRecorder& commands, const Recording& recording,
                                          const Attachments& a) {
    Guard hold(busy_);
    const auto& buffer = source(recording);
    if (checked(recording).reduced) throw std::logic_error("Duplicate occlusion recording");
    if (!active(recording.slot, a)) throw std::logic_error("Incompatible depth split");
    commands.imageBarrier(
        {a.depth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
         VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, 1,
         VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
         VK_ACCESS_SHADER_READ_BIT, VK_IMAGE_ASPECT_DEPTH_BIT});
    reduceImpl(commands, recording, a.view);
    commands.bufferBarrier({buffer.buffer, 0, buffer.size, VK_PIPELINE_STAGE_HOST_BIT,
                            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_HOST_WRITE_BIT,
                            VK_ACCESS_SHADER_READ_BIT});
    cullImpl(commands, recording);
    const auto& result = *output(recording.slot).buffer;
    commands.bufferBarrier({result.buffer, 0, result.size, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                            VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                            VK_ACCESS_INDIRECT_COMMAND_READ_BIT});
    resumeImpl(commands, recording, a.depth, a.colors);
}
} // namespace azurerender
