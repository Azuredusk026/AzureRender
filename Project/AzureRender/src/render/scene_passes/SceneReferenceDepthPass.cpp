#include "render/scene_passes/SceneReferenceDepthPass.hpp"
#include "render/scene_passes/SceneMaterialSampling.hpp"
#include "render/CameraProjection.hpp"
#include "render/SceneReferenceObjectVisibility.hpp"
#include "render/SceneInstanceSnapshot.hpp"
#include "resources/BinaryFile.hpp"
#include "scene/TransformParity.hpp"
#include <algorithm>
namespace azurerender {
namespace {
struct Building {
    bool& active;
    explicit Building(bool& v) : active(v) {
        if (v) throw std::logic_error("Reference depth construction is active");
        active = true;
    }
    ~Building() { active = false; }
    Building(const Building&) = delete;
    Building& operator=(const Building&) = delete;
};
} // namespace
SceneReferenceDepthPass::Demand SceneReferenceDepthPass::requested(Demand programs,
                                                                   const CameraViewDescriptor* camera) {
    const auto* calibration =
        camera && camera->referenceCalibration ? &*camera->referenceCalibration : nullptr;
    const bool depth = programs.depth || programs.visibility || programs.objects;
    const bool visibility = programs.visibility || programs.objects;
    if (!calibration) return {depth, visibility, programs.objects};
    return {depth || resolveReferenceCamera(*camera)->descriptor().produceSceneDepth,
            visibility || calibration->view.produceSceneVisibilityInputs,
            programs.objects || calibration->view.objectVisibility.has_value()};
}
SceneReferenceDepthPass::Demand
SceneReferenceDepthPass::active(const std::optional<PreparedReferenceCameraView>& camera) noexcept {
    if (!camera) return {};
    const auto& view = camera->descriptor();
    return {view.produceSceneDepth, view.produceSceneVisibilityInputs, view.objectVisibility.has_value()};
}
bool SceneReferenceDepthPass::usesStencil(const LoadedAsset& mesh) {
    return std::any_of(mesh.primitives.begin(), mesh.primitives.end(), [&](const AssetPrimitive& p) {
        return p.indexCount && mesh.materials.at(p.materialIndex).referenceDepthStencil != Role::Ordinary;
    });
}
bool SceneReferenceDepthPass::compatible(
    Demand demand, const std::shared_ptr<const ScreenObjectVisibilityNumerics>& numerics) const noexcept {
    return ready() == demand.depth && (!targets_ || targets_->visibilityInputs() == demand.visibility) &&
           hasObjects() == demand.objects && (!objects_ || numerics_ == numerics);
}
void SceneReferenceDepthPass::initialize(rhi::IRhi& backend, Demand demand, const Setup& setup) {
    Building guard(building_);
    if (ready()) throw std::logic_error("Reference depth already initialized");
    if ((demand.objects && !demand.visibility) || (demand.visibility && !demand.depth))
        throw std::invalid_argument("Reference visibility requires depth targets");
    if (!demand.depth) return;
    if (!setup.slots) throw std::invalid_argument("Reference depth requires frame slots");
    auto targets = std::make_unique<SceneReferenceDepthTargets>(backend, setup.extent, setup.slots,
                                                                demand.visibility, setup.stencil);
    std::unique_ptr<ScreenObjectVisibilityGpu> objects;
    if (demand.objects) {
        const ScreenObjectVisibilityNumerics defaults;
        objects = std::make_unique<ScreenObjectVisibilityGpu>(
            backend, setup.extent, setup.slots, ScreenObjectVisibilityShaders::load(setup.shaders),
            setup.numerics ? *setup.numerics : defaults);
    }
    targets_ = std::move(targets);
    objects_ = std::move(objects);
    if (objects_) numerics_ = setup.numerics;
    backend_ = &backend;
    slots_ = setup.slots;
}
void SceneReferenceDepthPass::reset() noexcept {
    if (building_) return;
    building_ = true;
    pending_.reset();
    submitted_.reset();
    objects_.reset();
    numerics_.reset();
    targets_.reset();
    backend_ = nullptr;
    slots_ = 0;
    building_ = false;
}
const SceneReferenceDepthTargets& SceneReferenceDepthPass::targets() const {
    if (!targets_) throw std::logic_error("Missing reference targets");
    return *targets_;
}
VkImageView SceneReferenceDepthPass::objectView(unsigned slot) const {
    if (!objects_) throw std::logic_error("Missing object visibility");
    return objects_->output(slot).view;
}
void SceneReferenceDepthPass::stage(unsigned slot, bool visibility, bool objects) {
    if (slot >= slots_ || (visibility && !targets().visibilityInputs()) ||
        (objects && (!visibility || !objects_)))
        throw std::invalid_argument("Invalid reference submission");
    pending_ = Submission{slot, visibility, objects, 0};
}
void SceneReferenceDepthPass::submit(std::uint64_t submission) noexcept {
    submitted_ = pending_;
    if (submitted_) submitted_->submission = submission;
    pending_.reset();
}
std::optional<SceneReferenceDepthCapture> SceneReferenceDepthPass::read() const {
    if (!targets_ || !submitted_) return std::nullopt;
    const auto& frame = *submitted_;
    const auto image = frame.objectVisibility ? objects_->output(frame.slot).image : VK_NULL_HANDLE;
    return targets_->read(frame.slot, frame.submission, frame.visibilityInputs, image);
}
VkStencilOpState SceneReferenceDepthPass::stencilState(Role role) noexcept {
    constexpr std::uint32_t protection = 1;
    const bool respect = role == Role::Respect;
    VkStencilOpState state{};
    state.failOp = VK_STENCIL_OP_KEEP;
    state.depthFailOp = VK_STENCIL_OP_KEEP;
    state.passOp = respect ? VK_STENCIL_OP_KEEP : VK_STENCIL_OP_REPLACE;
    state.compareOp = respect ? VK_COMPARE_OP_EQUAL : VK_COMPARE_OP_ALWAYS;
    state.compareMask = protection;
    state.writeMask = respect ? 0 : protection;
    state.reference = role == Role::Protect ? protection : 0;
    return state;
}

std::vector<std::array<std::uint32_t, 3>>
SceneReferenceDepthPass::spans(const std::vector<scene::SceneInstance>& instances) {
    std::vector<std::array<std::uint32_t, 3>> spans;
    bool previousMirrored = false;
    for (const auto& instance : instances) {
        const bool mirrored = scene::mirroredTransform(instance.model);
        if (!spans.empty() && spans.back()[0] == instance.meshKey && previousMirrored == mirrored &&
            std::uint64_t(spans.back()[1]) + spans.back()[2] == instance.sourceIndex) {
            ++spans.back()[2];
        } else {
            spans.push_back({instance.meshKey, instance.sourceIndex, 1});
            previousMirrored = mirrored;
        }
    }
    return spans;
}
void SceneReferenceDepthPass::recordObjects(rhi::ICommandRecorder& commands, unsigned slot,
                                            const SceneInstanceSnapshot& snapshot,
                                            const PreparedReferenceCameraView& camera, VkImageView atlas) {
    if (!objects_ || !camera.descriptor().objectVisibility || slot >= slots_)
        throw std::logic_error("Reference visibility is unavailable");
    if (snapshot.objectShadowPages.empty()) {
        objects_->recordNeutral(commands, slot);
        return;
    }
    ScreenObjectVisibilityInputs inputs;
    inputs.depth = targets_->rasterView(slot);
    inputs.normals = targets_->packedNormalView(slot);
    inputs.objectIds = targets_->objectIdView(slot);
    inputs.atlas = atlas;
    inputs.extent = objects_->output(slot).extent;
    inputs.atlasFormat = VK_FORMAT_D16_UNORM;
    inputs.atlasLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    inputs.objectDepth = ScreenObjectDepth::Forward;
    const auto view = sceneReferenceObjectVisibilityView(camera);
    const auto& calibration = camera.descriptor().objectVisibility->calibration;
    const auto records = sceneReferenceObjectVisibilityRecords(sceneReferenceObjectVisibilityFrame(camera),
                                                               snapshot.objectShadowPages,
                                                               calibration ? &*calibration : nullptr);
    objects_->record(commands, slot, inputs, view, records);
}

void SceneReferenceDepthPass::populateDepth(ScenePipelineResources::Depth& target,
                                            rhi::GraphicsPipelineDesc desc, Programs programs,
                                            const SceneMaterialSampling& sampling,
                                            MaterialUvGradientSupport support, bool visibilityInputs) {
    Building guard(building_);
    if (!ready() || (visibilityInputs && !targets().visibilityInputs()))
        throw std::logic_error("Reference depth attachments unavailable");
    if ((visibilityInputs ? target.visibility : target.reference)[0][0])
        throw std::logic_error("Reference pipeline group populated");
    validateMaterialUvGradientPolicy(MaterialUvGradientPolicy::MirroredCoarseY, support);
    const auto fragmentName = visibilityInputs ? "/reference_scene_visibility" : "/reference_scene_depth";
    const auto fragment = backend_->createShaderModule(readBinaryFile(
        programs.directory + fragmentName + (programs.indexed ? "_bindless.frag.spv" : ".frag.spv")));
    VkShaderModule visibilityVertex = VK_NULL_HANDLE;
    try {
        if (visibilityInputs) {
            const auto vertexPath = programs.directory + "/character_snapshot_depth_visibility" +
                                    (programs.skinning ? "_compute.vert.spv" : ".vert.spv");
            visibilityVertex = backend_->createShaderModule(sampling.readReferenceVertexProgram(vertexPath));
            desc.vertexShader = visibilityVertex;
        }
        desc.vertexSpecialization.push_back({7, VK_TRUE});
        desc.fragmentShader = fragment;
        desc.renderPass = targets_->renderPass();
        desc.colorAttachmentCount = targets_->visibilityInputs() ? 3 : 1;
        desc.colorWriteMasks.assign(desc.colorAttachmentCount, 0);
        desc.colorWriteMasks[0] = VK_COLOR_COMPONENT_R_BIT;
        if (visibilityInputs) {
            desc.colorWriteMasks[1] = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                      VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
            desc.colorWriteMasks[2] = VK_COLOR_COMPONENT_R_BIT;
        }
        desc.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        desc.minSampleShading = 0;
        desc.depthTest = true;
        desc.depthWrite = true;
        desc.depthCompare = VK_COMPARE_OP_GREATER;
        auto& pipelines = visibilityInputs ? target.visibility : target.reference;
        const bool stencilEnabled = targets_->stencilEnabled();
        const auto roles = stencilEnabled ? pipelines.size() : 1;
        for (std::size_t role = 0; role < roles; ++role) {
            if (stencilEnabled) desc.stencil = stencilState(static_cast<Role>(role));
            auto& orientations = pipelines[role];
            for (unsigned facing = 0; facing < orientations.size(); ++facing) {
                // The reference attachment stores rows in the opposite order to the scene view.
                desc.frontFace = facing == 1 ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE;
                desc.cullMode = programs.culling && facing != 2 ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
                orientations[facing] = backend_->createGraphicsPipeline(desc);
            }
        }
    } catch (...) {
        if (visibilityVertex) backend_->destroyShaderModule(visibilityVertex);
        backend_->destroyShaderModule(fragment);
        throw;
    }
    if (visibilityVertex) backend_->destroyShaderModule(visibilityVertex);
    backend_->destroyShaderModule(fragment);
}

void SceneReferenceDepthPass::populateOutline(ScenePipelineResources::Depth& target,
                                              rhi::GraphicsPipelineDesc desc, Programs programs) {
    Building guard(building_);
    if (!ready() || target.outline[0][0]) throw std::logic_error("Invalid reference outline group");
    const std::string binding = programs.indexed ? "_bindless" : "";
    const std::string skinning = programs.skinning ? "_compute" : "";
    VkShaderModule vertex = VK_NULL_HANDLE, fragment = VK_NULL_HANDLE;
    try {
        vertex = backend_->createShaderModule(readBinaryFile(
            programs.directory + "/reference_scene_outline_depth" + skinning + binding + ".vert.spv"));
        fragment = backend_->createShaderModule(
            readBinaryFile(programs.directory + "/reference_scene_depth" + binding + ".frag.spv"));
        desc.vertexShader = vertex;
        desc.fragmentShader = fragment;
        desc.renderPass = targets_->renderPass();
        desc.colorAttachmentCount = targets_->visibilityInputs() ? 3 : 1;
        desc.colorWriteMasks.assign(desc.colorAttachmentCount, 0);
        desc.colorWriteMasks[0] = VK_COLOR_COMPONENT_R_BIT;
        desc.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        desc.minSampleShading = 0;
        desc.depthTest = true;
        desc.depthWrite = true;
        desc.depthCompare = VK_COMPARE_OP_GREATER;
        desc.cullMode = programs.culling ? VK_CULL_MODE_FRONT_BIT : VK_CULL_MODE_NONE;
        const auto roles = targets_->stencilEnabled() ? target.outline.size() : 1;
        for (std::size_t role = 0; role < roles; ++role) {
            if (role == 1) desc.stencil = stencilState(Role::Respect);
            auto& orientations = target.outline[role];
            for (unsigned facing = 0; facing < orientations.size(); ++facing) {
                desc.frontFace = facing ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE;
                orientations[facing] = backend_->createGraphicsPipeline(desc);
            }
        }
    } catch (...) {
        if (fragment) backend_->destroyShaderModule(fragment);
        if (vertex) backend_->destroyShaderModule(vertex);
        throw;
    }
    backend_->destroyShaderModule(fragment);
    backend_->destroyShaderModule(vertex);
}

} // namespace azurerender
