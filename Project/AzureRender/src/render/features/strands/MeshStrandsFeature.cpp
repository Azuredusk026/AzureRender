#include "render/features/strands/MeshStrandsFeature.hpp"
#include "render/features/strands/StrandDraw.hpp"
#include "render/features/strands/StrandFrame.hpp"

#include "assets/GltfLoader.hpp"
#include "render/features/FeatureViewMatrices.hpp"
#include "render/UniversalFrameData.hpp"
#include "render/RenderSettings.hpp"
#include "scene/RenderComponentSet.hpp"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <optional>

namespace azurerender {
namespace {
using namespace strands;
using namespace internal;
using Settings = scene::MeshStrands;
using Buffer = std::unique_ptr<FeatureBuffer>;
constexpr auto compute = VK_SHADER_STAGE_COMPUTE_BIT;
constexpr auto vertex = VK_SHADER_STAGE_VERTEX_BIT;
constexpr auto storage = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
constexpr auto stateBytes = 4 * sizeof(Vec4);

const Settings* settings(const scene::SceneNodeDesc& node) {
    return node.renderComponents ? node.renderComponents->get<Settings>() : nullptr;
}

Groom sampleGroom(const RenderViewContext& view, const std::string& source, const Settings& s) {
    const auto& resources = view.scene.resources;
    const auto item = std::find_if(resources.begin(), resources.end(), [&](const auto& r) { return r.id == source; });
    if (source.empty() || item == resources.end()) throw std::invalid_argument("Missing strand mesh: " + source);
    const auto key = std::filesystem::u8path(item->path).lexically_normal().generic_u8string();
    if (view.preparedMeshes) {
        const auto found = view.preparedMeshes->find(key);
        if (found != view.preparedMeshes->end() && found->second) return buildGroom(*found->second, s);
    }
    return buildGroom(loadGltfAsset(item->path), s);
}

template<class T>
Buffer upload(const RenderDeviceContext& device, const std::vector<T>& items) {
    const auto bytes = sizeof(T) * items.size();
    FeatureBuffer stage(*device.allocator, bytes, true, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    std::memcpy(stage.value().mapped, items.data(), bytes);
    device.allocator->flush(stage.value(), 0, bytes);
    auto buffer = std::make_unique<FeatureBuffer>(*device.allocator, bytes, false,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    device.rhi->copyBuffer(stage.value(), buffer->value(), bytes);
    return buffer;
}

Vec4 pack(const Vector3& v, float w) { return {v[0], v[1], v[2], w}; }

void lighting(const UniversalLightData& frame, const SkySettings& sky, Parameters& out) {
    out.sun = {-.48F, .72F, .5F, 0};
    out.irradiance = {1.18F, 1.04F, .92F, 0};
    out.rim = {.55F, .42F, -.72F, 0};
    out.rimLight = {.35F, .4F, .56F, 0};
    if (const auto& world = sky.world.radiance) {
        for (unsigned i = 0; i < out.world.size(); ++i)
            out.world[i] = pack(scaleVector(world->diffuse[i], sky.intensity), 0);
        const float angle = sky.rotationDegrees * .01745329252F;
        out.world[0][3] = 1.F;
        out.world[1][3] = std::cos(angle);
        out.world[2][3] = std::sin(angle);
        if (frame.sceneLightingEnabled) {
            out.irradiance = {};
            out.rimLight = {};
        }
    }
    if (!frame.sceneLightingEnabled || !frame.lights) return;
    unsigned count = 0;
    for (const auto& light : *frame.lights) {
        if (!light.enabled || light.shape.type != LightKind::Directional || vectorLength(light.shape.direction) < 1.e-6F)
            continue;
        const auto direction = pack(normalize(scaleVector(light.shape.direction, -1.F)), 0);
        const auto color = pack(scaleVector(light.color, light.intensity / 3.14159265F), 0);
        if (!count++) { out.sun = direction; out.irradiance = color; }
        else { out.rim = direction; out.rimLight = color; break; }
    }
}

struct Surface {
    std::string id, resource;
    Settings config;
    Buffer roots, anchors;
    std::vector<Vec4> depthSamples;
    std::array<Buffer, 2> state;
    std::vector<Buffer> parameters;
    History committed;
    std::optional<History> pending;
    Surface(const RenderDeviceContext& device, const RenderViewContext& view, const scene::SceneNodeDesc& node)
        : id(node.id), resource(node.resourceId), config(*settings(node)) {
        const auto range = device.descriptorLimits.maxStorageBufferRange;
        if (range && std::max(config.capacity * sizeof(Root), config.guides * stateBytes) > range)
            throw std::runtime_error("Strand buffers exceed device storage range on " + id);
        try {
            const auto groom = sampleGroom(view, resource, config);
            // A fixed prefix is uniformly distributed and independent of live LOD.
            for (std::size_t i = 0; i < std::min<std::size_t>(128, groom.roots.size()); ++i)
                depthSamples.push_back(groom.roots[i].positionLength);
            roots = upload(device, groom.roots);
            anchors = upload(device, groom.anchors);
        } catch (const std::exception& e) {
            throw std::runtime_error("Strand mesh on " + id + ": " + e.what());
        }
        for (auto& buffer : state)
            buffer = std::make_unique<FeatureBuffer>(*device.allocator, config.guides * stateBytes, false);
        for (unsigned i = 0; i < device.maxFramesInFlight; ++i)
            parameters.push_back(std::make_unique<FeatureBuffer>(*device.allocator, sizeof(Parameters), true));
    }
};
} // namespace

struct MeshStrandsFeature::View {
    std::vector<Surface> surfaces;
    std::unique_ptr<FeatureBindings> bindings;
    std::unique_ptr<FeatureComputeKernel> solver;
    std::unique_ptr<StrandDraw> draw;
    std::shared_ptr<const scene::SceneDescription> frame;
    double seconds{};
    SkySettings sky;
};

MeshStrandsFeature::MeshStrandsFeature() = default;
MeshStrandsFeature::~MeshStrandsFeature() = default;

void MeshStrandsFeature::attach(const RenderContext& context) {
    auto& v = *(view_ = std::make_unique<View>());
    const auto& device = context.deviceContext();
    const auto& view = context.viewContext();
    std::size_t count = 0, capacity = 0;
    for (const auto& node : view.scene.nodes)
        if (const auto* s = settings(node)) { ++count; capacity += s->capacity; }
    if (!count) return;
    if (count > 64 || capacity > 4 * Settings::maxRoots)
        throw std::invalid_argument("Strand view exceeds 64 nodes or 2097152 roots");
    if (!device.rhi || !device.allocator || !device.computeShaders ||
        !device.rhi->supportsSampledImage(VK_FORMAT_R16G16B16A16_SFLOAT, false) ||
        !device.rhi->supportsSampledImage(VK_FORMAT_R16G16_SFLOAT, false) ||
        !device.maxFramesInFlight || view.rasterizationSamples != VK_SAMPLE_COUNT_1_BIT)
        throw std::runtime_error("Mesh strands need compute, RGBA16F and RG16F sampling, and single-sample scene depth");
    for (const auto& node : view.scene.nodes)
        if (settings(node)) v.surfaces.emplace_back(device, view, node);
    v.bindings = std::make_unique<FeatureBindings>(*device.rhi, std::vector<rhi::DescriptorBindingDesc>{
        {0, storage, 1, vertex}, {1, storage, 1, compute | vertex}, {2, storage, 1, compute},
        {3, storage, 1, compute | vertex}, {4, storage, 1, compute | vertex}},
        static_cast<unsigned>(count) * device.maxFramesInFlight, rhi::PushConstantRangeDesc{});
    v.solver = std::make_unique<FeatureComputeKernel>(*device.rhi, view.shaderDirectory + "/strand_guide.comp.spv",
                                                       v.bindings->layout(), 1);
    for (unsigned i = 0; i < v.surfaces.size(); ++i) {
        auto& surface = v.surfaces[i];
        for (unsigned slot = 0; slot < device.maxFramesInFlight; ++slot) {
            const auto set = i * device.maxFramesInFlight + slot;
            v.bindings->buffer(set, 0, surface.roots->value());
            v.bindings->buffer(set, 1, surface.anchors->value());
            v.bindings->buffer(set, 4, surface.parameters[slot]->value());
        }
    }
}

void MeshStrandsFeature::prepare(const SceneFrameData& frame) {
    if (!view_) return;
    onFrameAbandoned();
    view_->frame = frame.sceneSnapshot;
    if (frame.renderSettings) view_->sky = frame.renderSettings->sky;
    view_->seconds = frame.simulationPresentationSeconds.value_or(frame.timeSeconds);
}

void MeshStrandsFeature::declarePasses(RenderGraph& graph, const SceneGraphResources& scene,
        const RenderContext& context, RenderGraphBlackboard& board) {
    if (!view_ || !view_->frame) return;
    auto& v = *view_;
    const auto& snapshot = *v.frame;
    const auto& camera = board.require(universal::camera);
    const auto& eye = camera.camera.view;
    const auto extent = camera.renderExtent;
    if (!extent.width || !extent.height || v.surfaces.empty()) return;
    const unsigned slot = camera.frameSlot;
    const float aspect = float(camera.projectionExtent.width) / float(camera.projectionExtent.height);
    const auto& vp = featureViewMatrices(board, eye, aspect).viewProjection;
    const auto transforms = scene::resolveNodeWorldTransforms(snapshot);
    Parameters p{};
    p.vp = vp;
    p.eyeTime = pack(eye.position, static_cast<float>(v.seconds));
    p.viewport = {float(extent.width), float(extent.height), aspect,
                  .5F * extent.height * std::abs(cameraProjectionMatrix(eye, aspect)[5])};
    lighting(board.require(universal::lighting), v.sky, p);
    struct Active {
        unsigned index;
        const Settings* controls;
        const Matrix4* model;
    };
    std::vector<Active> active;
    DepthRange depth;
    for (unsigned i = 0; i < v.surfaces.size(); ++i) {
        auto& surface = v.surfaces[i];
        surface.pending = History{};
        const auto node = std::find_if(snapshot.nodes.begin(), snapshot.nodes.end(),
                                       [&](const auto& n) { return n.id == surface.id; });
        if (node == snapshot.nodes.end() || !node->visible) continue;
        const auto* input = settings(*node);
        if (!input || !input->enabled || input->density <= 0 || input->reveal <= 0) continue;
        const auto& s = *input;
        if (surface.resource != node->resourceId || !s.sameGroom(surface.config))
            throw std::invalid_argument("Reload strand topology after changing mesh, map, capacity, guides or seed: " + node->id);
        const auto& model = transforms[static_cast<std::size_t>(node - snapshot.nodes.begin())];
        const auto mvp = multiply(vp, model);
        for (const auto& root : surface.depthSamples) depth.include(mvp, root);
        active.push_back({i, input, &model});
    }
    if (active.empty()) return;
    const auto weights = depth.coefficients();
    std::vector<RibbonBatch> batches;
    batches.reserve(active.size());
    for (const auto& [i, input, model] : active) {
        auto& surface = v.surfaces[i];
        const auto& s = *input;
        p.model = *model;
        const auto step = advance(surface.committed, v.seconds, snapshot.layoutGeneration, p.model);
        surface.pending = step.next;
        p.previous = step.reset ? p.model : surface.committed.model;
        p.size = {s.length, s.diameter, s.clumping, s.rootShade};
        p.tint = pack(s.tint, s.reveal);
        p.tip = pack(s.tipTint, s.density);
        p.scattering = {s.specular, s.transmission, s.roughness, s.stiffness};
        p.wind = pack(s.wind, s.brushRadius);
        p.brush = pack(s.brush, 0);
        p.selection = {s.guides, s.segments, s.view, step.steps};
        p.simulation = {step.reset ? 1.F : 0.F, static_cast<float>(step.next.time), weights[0], weights[1]};
        const auto& stream = *surface.parameters.at(slot);
        std::memcpy(stream.value().mapped, &p, sizeof(p));
        context.allocator->flush(stream.value(), 0, sizeof(p));
        const auto descriptor = i * context.maxFramesInFlight + slot;
        const auto& source = *surface.state[surface.committed.buffer];
        const auto& output = *surface.state[step.next.buffer];
        v.bindings->buffer(descriptor, 2, source.value());
        v.bindings->buffer(descriptor, 3, output.value());
        const auto set = v.bindings->set(descriptor);
        const auto dispatch = graph.addCommandPass("strands.guides." + surface.id,
            [solver = v.solver.get(), set, groups = (s.guides + 63) / 64](auto& cmd) {
                solver->dispatchNoPush(cmd, 0, set, groups, 1);
            });
        const auto anchors = surface.anchors->import(graph, "strands.anchors");
        const auto state = output.import(graph, "strands.state");
        const auto params = stream.import(graph, "strands.frame", true);
        graph.use(dispatch, anchors, RenderGraphUsage::Storage, false);
        graph.use(dispatch, params, RenderGraphUsage::Storage, false);
        graph.use(dispatch, source.import(graph, "strands.previous"), RenderGraphUsage::Storage, false);
        graph.use(dispatch, state, RenderGraphUsage::Storage, true);
        const auto count = s.view == 1 ? s.guides :
            std::max(1U, static_cast<unsigned>(std::lround(s.capacity * s.density)));
        batches.push_back({set, s.segments, count, surface.roots->import(graph, "strands.roots"), anchors, state, params});
    }
    if (!v.draw) v.draw = std::make_unique<StrandDraw>(context.deviceContext(), context.viewContext(), v.bindings->layout());
    v.draw->schedule(graph, scene, slot, std::move(batches));
}

void MeshStrandsFeature::onFrameSubmitted(std::uint64_t) noexcept {
    if (!view_) return;
    for (auto& s : view_->surfaces) {
        if (s.pending) s.committed = *s.pending;
        s.pending.reset();
    }
}
void MeshStrandsFeature::onFrameAbandoned() noexcept {
    if (view_) for (auto& s : view_->surfaces) s.pending.reset();
}
void MeshStrandsFeature::resize(const RenderContext&) { if (view_) view_->draw.reset(); }
void MeshStrandsFeature::detach(const RenderContext&) noexcept { view_.reset(); }

} // namespace azurerender
