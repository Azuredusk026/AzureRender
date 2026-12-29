#include "render/features/granular/GranularSurfaceFeature.hpp"
#include "render/features/granular/SurfaceDraw.hpp"
#include "render/features/granular/SurfaceField.hpp"
#include "render/features/EnvironmentSelection.hpp"
#include "render/features/VolumeLighting.hpp"
#include "assets/GltfLoader.hpp"

#include <algorithm>
#include <filesystem>

namespace azurerender {
namespace {
using namespace granular;
struct Candidate {
    History state;
    Activity activity;
    ContactSpray spray;
    Refinement refinement;
    RenderGraph::ResourceId field{};
};

using PreparedMeshes = decltype(RenderViewContext::preparedMeshes);

HeightGrid gridFor(const scene::SceneDescription& scene, const std::string& source, PreparedMeshes meshes) {
    if (source.empty()) return readHeightGrid(nullptr);
    const auto& list = scene.resources;
    const auto found = std::find_if(list.begin(), list.end(), [&](const auto& r) { return r.id == source; });
    if (found == list.end()) throw std::invalid_argument("Unknown height resource: " + source);
    try {
        const auto key = std::filesystem::u8path(found->path).lexically_normal().generic_u8string();
        if (meshes) {
            const auto cached = meshes->find(key);
            if (cached != meshes->end() && cached->second)
                return readHeightGrid(cached->second.get());
        }
        const auto mesh = loadGltfAsset(found->path);
        return readHeightGrid(&mesh);
    } catch (const std::exception& error) {
        throw std::invalid_argument("Height resource " + source + ": " + error.what());
    }
}

SurfaceView sample(const SceneFrameData& frame, const scene::GranularSurface& settings) {
    SurfaceView result;
    result.settings = settings;
    result.input.seconds = frame.simulationPresentationSeconds.value_or(frame.timeSeconds);
    result.input.position = {frame.camera.view.position[0], frame.camera.view.position[2]};
    const auto& scene = *frame.sceneSnapshot;
    result.generation = scene.layoutGeneration;
    if (settings.actor.empty()) return result;
    const auto actor = std::find_if(scene.nodes.begin(), scene.nodes.end(),
                                    [&](const auto& node) { return node.id == settings.actor; });
    if (actor == scene.nodes.end()) throw std::invalid_argument("Missing surface actor: " + settings.actor);
    if (!actor->parentId.empty()) throw std::invalid_argument("Surface actor must be a root node");
    result.input.position = {actor->translation[0], actor->translation[2]};
    for (const auto& channel : frame.animations)
        if (channel.node == settings.actor && channel.surfaceContacts) {
            result.input.contacts = *channel.surfaceContacts;
            break;
        }
    return result;
}
} // namespace

struct GranularSurfaceFeature::View {
    struct Resources {
        std::string source;
        SurfaceField field;
        SurfaceDraw surface;
        Resources(const RenderDeviceContext& device, const RenderViewContext& view,
                  const std::string& height, PreparedMeshes meshes)
            : source(height), field(*device.rhi, view.shaderDirectory),
              surface(device, gridFor(view.scene, height, meshes)) {}
    };
    std::unique_ptr<Resources> resources;
    std::optional<SurfaceView> frame;
    std::optional<Candidate> pending;
    History history;
    Activity activity;
    ContactSpray spray;
    std::uint64_t generation{};
    void initialize(const RenderDeviceContext&, const RenderViewContext&,
                    const std::string& source, PreparedMeshes meshes = nullptr);
};

GranularSurfaceFeature::GranularSurfaceFeature() = default;
GranularSurfaceFeature::~GranularSurfaceFeature() = default;

void GranularSurfaceFeature::attach(const RenderContext& context) {
    view_ = std::make_unique<View>();
    scene::GranularSurface settings;
    const auto& view = context.viewContext();
    if (selectEnvironmentComponent(&view.scene, settings))
        view_->initialize(context.deviceContext(), view, settings.heightResource, view.preparedMeshes);
}

void GranularSurfaceFeature::View::initialize(const RenderDeviceContext& context, const RenderViewContext& view,
                                              const std::string& source, PreparedMeshes meshes) {
    if (!context.computeShaders || !context.allocator || !context.rhi || !context.maxFramesInFlight)
        throw std::runtime_error("Granular surface requires compute and a view resource allocator");
    if (context.descriptorLimits.maxStorageBufferRange &&
        context.descriptorLimits.maxStorageBufferRange < SurfaceField::bytes)
        throw std::runtime_error("Granular field exceeds the device storage buffer range");
    resources = std::make_unique<Resources>(context, view, source, meshes);
}

void GranularSurfaceFeature::prepare(const SceneFrameData& frame) {
    if (!view_) return;
    auto& v = *view_;
    v.pending.reset();
    v.frame.reset();
    scene::GranularSurface settings;
    if (!selectEnvironmentComponent(frame.sceneSnapshot.get(), settings)) return;
    if (v.resources && settings.heightResource != v.resources->source)
        throw std::invalid_argument("Height resource changed without reloading the view");
    v.frame = sample(frame, settings);
}

void GranularSurfaceFeature::declareStagePasses(RenderFeatureStage phase, RenderGraph& graph,
        const SceneGraphResources& resources, const RenderContext& context, RenderGraphBlackboard& board) {
    const auto extent = context.viewContext().renderExtent;
    if (!view_ || !view_->frame || !extent.width || !extent.height) return;
    if (phase == RenderFeatureStage::ComputePrepass) {
        requireVolumeLighting(board);
        auto& v = *view_;
        const auto& frame = *v.frame;
        // A late enable is outside the synchronous prepared-mesh lease.
        if (!v.resources) v.initialize(context.deviceContext(), context.viewContext(), frame.settings.heightResource);
        const auto step = evolve(v.generation == frame.generation ? v.history : History{}, frame.input, frame.settings);
        auto& candidate = v.pending.emplace();
        candidate.state = step.next;
        candidate.activity = v.activity;
        candidate.refinement = candidate.activity.update(step);
        candidate.spray = v.spray;
        candidate.spray.advance(step, frame.input.contacts.speed);
        candidate.field = v.resources->field.schedule(graph, step);
    } else if (phase == stage()) declarePasses(graph, resources, context, board);
}

void GranularSurfaceFeature::declarePasses(RenderGraph& graph, const SceneGraphResources&,
        const RenderContext& context, RenderGraphBlackboard& board) {
    if (!view_ || !view_->frame || !view_->pending) return;
    auto& v = *view_;
    const auto& pending = *v.pending;
    const SurfaceBatch batch{pending.state, pending.refinement, pending.spray, pending.field,
                             v.resources->field.at(pending.state.buffer)};
    v.resources->surface.draw(graph, context.deviceContext(), context.viewContext(),
                              context.frameContext(board), *v.frame, batch);
}

void GranularSurfaceFeature::onFrameSubmitted(std::uint64_t) noexcept {
    if (!view_) return;
    auto& v = *view_;
    if (!v.frame) v.history = {};
    if (!v.pending) return;
    v.history = v.pending->state;
    v.activity = std::move(v.pending->activity);
    v.spray = v.pending->spray;
    v.generation = v.frame->generation;
    v.pending.reset();
}

void GranularSurfaceFeature::onFrameAbandoned() noexcept {
    if (view_) view_->pending.reset();
}
void GranularSurfaceFeature::resize(const RenderContext&) {
    if (view_ && view_->resources) view_->resources->surface.resize();
}
void GranularSurfaceFeature::detach(const RenderContext&) noexcept { view_.reset(); }
} // namespace azurerender
