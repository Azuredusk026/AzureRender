#include "scenes/mesh/ReflectionFeature.hpp"
#include "scenes/mesh/MeshInventory.hpp"
#include "scenes/mesh/MeshViewData.hpp"
#include "scenes/mesh/MeshMaterialResources.hpp"
#include "scenes/mesh/MeshDrawEncoder.hpp"
#include "scenes/mesh/SkinningAndCullingFeature.hpp"
#include "scenes/mesh/SurfaceResources.hpp"
#include "render/MotionVectorTarget.hpp"
#include "render/RenderMath.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "scene/RenderComponentSet.hpp"
#include <algorithm>
#include <cstring>

namespace azurerender {
void ReflectionFeature::attach(const RenderContext& context) {
    reflection_.planarIndex = PlanarReflectionView::select(view_.scene);
    reflection_.planarSources.reset(view_.scene, reflection_.planarIndex);
    if (reflection_.planarIndex) {
        const auto& plane =
            *view_.scene.nodes[*reflection_.planarIndex].renderComponents->get<scene::PlanarReflector>();
        reflection_.planar = std::make_unique<PlanarReflectionGpu>(
            *device_.rhi, mesh::kMaxFramesInFlight, context.renderExtent, context.depthFormat, plane);
        const auto extent = reflection_.planar->extent();
        RuntimeDiagnostics::instance().info("render", "Planar reflection target: " + std::to_string(extent.width) +
                                                          "x" + std::to_string(extent.height));
    }
    createScreenReflectionResources(context);
}

void ReflectionFeature::resize(const RenderContext& context) {
    detach(context);
    attach(context);
}

void ReflectionFeature::bindDescriptors() {
    reflection_.descriptorPublished.fill(false);
    if (reflection_.planar)
        reflection_.planar->initialize(bindings_.shaderDirectory, bindings_.descriptors.layout(),
                                       bindings_.bindlessTextures);
}

void ReflectionFeature::detach(const RenderContext&) noexcept {
    reflection_.planar.reset();
    reflection_.planarIndex.reset();
    reflection_.planarView.reset();
    reflection_.planarSources.reset(view_.scene, {});

    destroyScreenReflectionResources();
}

void ReflectionFeature::onFrameAbandoned() noexcept {
    reflection_.pendingSlot.reset();
    reflection_.pendingView.reset();
}
void ReflectionFeature::onFrameSubmitted(std::uint64_t submission) noexcept {
    if (reflection_.pendingSlot && submission > reflection_.historySubmission) {
        reflection_.historySlot = *reflection_.pendingSlot;
        reflection_.historySubmission = submission;
        if (reflection_.pendingView) {
            reflection_.historyView = *reflection_.pendingView;
            reflection_.historyJitterUv = reflection_.pendingJitterUv;
        }
    }
    reflection_.pendingSlot.reset();
    reflection_.pendingView.reset();
}

void ReflectionFeature::prepare(const SceneFrameData& frame) {
    reflection_.pendingSlot.reset();
    reflection_.pendingView.reset();
    reflection_.historyValid[view_.currentFrame] = false;
    reflection_.motionUvOffsets[view_.currentFrame] = {};
    reflection_.inputSubmissions[view_.currentFrame] = 0;

    if (screenReflectionPrepared()) publishScreenReflectionOutput(static_cast<unsigned>(frame.currentFrame));
    const bool lit = view_.settings && view_.settings->sceneLightingEnabled;
    auto* camera = static_cast<char*>(bindings_.uniformBuffers.at(frame.currentFrame).mapped);
    reflection_.planarView.reset();
    if (!reflection_.planar || !lit) return;
    const auto i = *reflection_.planarIndex;
    const auto& node = view_.scene.nodes.at(i);
    const auto* plane = node.renderComponents ? node.renderComponents->get<scene::PlanarReflector>() : nullptr;
    if (!plane) throw std::invalid_argument("Planar reflector layout requires a scene reload");
    if (!node.resourceId.empty() && !node.visible) return;
    auto view = PlanarReflectionView::make(*plane, view_.transforms.resolve(view_.scene).at(i),
                                           view_.cameraPosition, view_.staticCamera.screenReflectionWorldToClip);
    if (!view) return;
    // Empty mirrors still clear their attachments. Do not schedule occluder
    // draws or fetch a zero-coverage texture when every marked source is out.
    if (plane->markedOnly) {
        const auto& instances = skin_.snapshot->instances;
        if (std::none_of(instances.begin(), instances.end(), [&](const auto& instance) {
                const auto& box = instance.worldBounds;
                return reflection_.planarSources.includes(instance.nodeId) &&
                       view->accepts(box.minimum, box.maximum);
            }))
            return;
    }
    reflection_.planarView = *view;
    view_.staticCamera.planar = view->parameters;
    std::memcpy(camera + offsetof(mesh::UniformBufferObject, planar), &view_.staticCamera.planar,
                sizeof(view_.staticCamera.planar));
}

std::shared_ptr<const PlanarReflectionGpu::Draws> ReflectionFeature::freezeReflectionDraws(std::size_t slot) const {
    auto draws = std::make_shared<PlanarReflectionGpu::Draws>();
    if (!reflection_.planarView) return draws;
    if (!skin_.snapshot) throw std::logic_error("Expected the submitted scene snapshot");
    PlanarReflectionGpu::Inputs inputs{*inventory_.gpu, inventory_.materials, bindings_.descriptors,
                                       skin_.snapshot->nodeWorldOpacities, slot};
    bool active = false;
    // The main eye's visible subset omits objects reflected from off screen.
    const auto& instances = skin_.snapshot->instances;
    for (std::size_t i = 0; i < instances.size(); ++i) {
        const auto& instance = instances[i];
        inputs.instance = static_cast<std::uint32_t>(i);
        const auto& bounds = instance.worldBounds;
        if (!reflection_.planarView->accepts(bounds.minimum, bounds.maximum)) continue;
        const auto key = instance.meshKey;
        const auto& mesh = inventory_.meshes.at(key);
        const auto& pose = skin_.instancePoses.at(instance.sourceIndex);
        inputs.radiance = reflection_.planarSources.includes(instance.nodeId);
        const auto before = draws->size();
        reflection_.planar->append(*draws, inputs, mesh, key, instance.model, pose.jointBase, pose.morph);
        active |= inputs.radiance && draws->size() > before;
    }
    if (!active) draws->clear();
    return draws;
}

std::optional<CharacterResource> ReflectionFeature::declarePlanar(RenderGraph& graph, const RenderContext& context,
                                                                  const CharacterGeometryBindings& geometry,
                                                                  std::optional<CharacterResource> grid) {
    std::optional<RenderGraph::ResourceId> mirror;
    if (reflection_.planar) {
        const auto slot = context.currentFrame;
        const auto draws = freezeReflectionDraws(slot);
        const auto pass = graph.addGraphicsPass(
            "character-planar-view", reflection_.planar->begin(slot),
            [owner = reflection_.planar.get(), draws](rhi::ICommandRecorder& cmd) { owner->record(cmd, *draws); });
        mirror = graph.addResource("character-planar-radiance");
        graph.write(pass, *mirror);
        geometry.use(graph, pass, false);
        if (grid) graph.use(pass, *grid, RenderGraphUsage::FragmentStorage, false);
    }
    return mirror;
}
} // namespace azurerender
