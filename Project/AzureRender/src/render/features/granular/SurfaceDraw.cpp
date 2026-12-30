#include "render/features/granular/SurfaceDraw.hpp"
#include "render/features/FeatureViewMatrices.hpp"
#include "render/features/VolumeLighting.hpp"
#include "render/UniversalFrameData.hpp"

#include <cmath>
#include <cstring>

namespace azurerender::granular {
namespace {
constexpr VkShaderStageFlags graphics = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
struct Push {
    internal::Matrix4 viewProjection;
    Vec4 eye, sun, window;
};
struct Parameters {
    std::array<internal::Matrix4, 4> cascades{};
    Vec4 splits{}, forward{}, light{}, shade{}, haze{}, chart{}, actor{}, pulse{};
    std::array<Vec4, 2> soles{};
    Vec4 support{};
    std::array<std::uint32_t, 4> lattice{coordinateBits, coordinateMask, encodedOrigin, tileUnits};
};
static_assert(sizeof(Push) == 112 && sizeof(Parameters) == 448 && sizeof(Tile) == 8);
constexpr auto viewBytes = sizeof(Parameters) + maxInstances * sizeof(Tile);

Vec4 pack(const internal::Vector3& xyz, float w) { return {xyz[0], xyz[1], xyz[2], w}; }

internal::Vector3 sunDirection(const UniversalLightData& frame) {
    if (frame.lights)
        for (const auto& light : *frame.lights)
            if (light.enabled && light.shape.type == LightKind::Directional)
                return internal::normalize(internal::scaleVector(light.shape.direction, -1.F));
    return internal::normalize(internal::Vector3{-.48F, .39F, -.79F});
}
} // namespace

void SurfaceDraw::Slot::updateIndices(rhi::IGpuAllocator& allocator, const Refinement& active) {
    if (previous && previous->mask == active.mask) return;
    const auto& gpu = indices->value();
    const auto& view = parameters->value();
    auto* base = static_cast<std::uint32_t*>(gpu.mapped);
    auto* origins = reinterpret_cast<Tile*>(static_cast<std::byte*>(view.mapped) + sizeof(Parameters));
    const bool first = !previous;
    if (first) writeTemplates(base, origins);
    draws = writeLocalGrid(base, origins, active);
    const auto skip = first ? 0U : fixedIndices;
    const auto total = fixedIndices + draws.back().indexCount;
    if (total > skip) allocator.flush(gpu, skip * sizeof(*base), (total - skip) * sizeof(*base));
    const auto start = first ? 0U : fineStart;
    const auto end = fineStart + active.mask.count();
    if (end > start) allocator.flush(view, sizeof(Parameters) + start * sizeof(Tile), (end - start) * sizeof(Tile));
    previous = active;
}

SurfaceDraw::SurfaceDraw(const RenderDeviceContext& context, const HeightGrid& height)
    : chart_(height.chart), slots_(context.maxFramesInFlight), point_(*context.rhi, VK_FILTER_NEAREST),
      bindings_(*context.rhi, {{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, graphics},
                               {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, graphics},
                               {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT},
                               {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT}},
                context.maxFramesInFlight, {graphics, sizeof(Push)}) {
    auto& allocator = *context.allocator;
    const auto bytes = height.samples.size() * sizeof(Vec4);
    if (context.descriptorLimits.maxStorageBufferRange && bytes > context.descriptorLimits.maxStorageBufferRange)
        throw std::runtime_error("Granular height grid exceeds the device storage buffer range");
    FeatureBuffer staging(allocator, bytes, true, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    std::memcpy(staging.value().mapped, height.samples.data(), bytes);
    allocator.flush(staging.value(), 0, bytes);
    heights_ = std::make_unique<FeatureBuffer>(allocator, bytes, false,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    context.rhi->copyBuffer(staging.value(), heights_->value(), bytes);
    for (unsigned i = 0; i < slots_.size(); ++i) {
        auto& slot = slots_[i];
        slot.parameters = std::make_unique<FeatureBuffer>(allocator, viewBytes, true);
        slot.indices = std::make_unique<FeatureBuffer>(allocator, maxIndices * sizeof(std::uint32_t), true,
                                                       VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        bindings_.buffer(i, 1, slot.parameters->value());
        bindings_.buffer(i, 2, heights_->value());
    }
}

void SurfaceDraw::draw(RenderGraph& graph, const RenderDeviceContext& device, const RenderViewContext& view,
                       const RenderFrameContext& current, const SurfaceView& frame, const SurfaceBatch& batch) {
    auto& board = current.blackboard;
    const auto& res = board.require(universal::resources);
    const auto& projection = board.require(universal::camera);
    const float aspect = float(projection.projectionExtent.width) / float(projection.projectionExtent.height);
    const auto& state = batch.state;
    const auto& settings = frame.settings;
    const auto& camera = projection.camera.view;
    const auto slot = current.recording.currentFrame;
    auto& gpu = slots_.at(slot);
    gpu.updateIndices(*device.allocator, batch.active);
    if (!layer_)
        layer_ = std::make_unique<FeatureColorPass>(device, view, "granular_surface.vert", "granular_surface.frag",
                                                     bindings_.layout(), true);
    const auto* lights = board.find(volumeLighting);
    const auto* sun = lights && lights->sun ? &*lights->sun : nullptr;
    const auto& contact = frame.input.contacts;
    const auto& motion = contact.motion;
    Parameters params;
    if (sun) {
        params.cascades = sun->projections;
        params.splits = sun->splits;
    }
    const auto forward = internal::normalize(internal::subtract(camera.target, camera.position));
    params.forward = pack(forward, camera.farPlane);
    params.light = pack(settings.lightColor, settings.rippleStrength);
    params.shade = pack(settings.shadeColor, settings.sparkle);
    params.haze = pack(settings.hazeColor, settings.hazeDistance);
    params.chart = chart_;
    params.actor = {state.position[0], state.position[1], motion.charge, contact.grounded ? 1.F : 0.F};
    params.pulse = {motion.pulseCenter[0], motion.pulseCenter[1], motion.pulseAge, motion.pulseStrength};
    for (unsigned i = 0; i < params.soles.size(); ++i) {
        const auto& shoe = state.shoes[i];
        params.soles[i] = shoe.segment;
        params.support[2 * i] = shoe.load[0];
        params.support[2 * i + 1] = shoe.load[1];
    }
    const auto& buffer = gpu.parameters->value();
    std::memcpy(buffer.mapped, &params, sizeof(params));
    device.allocator->flush(buffer, 0, sizeof(params));
    bindings_.buffer(slot, 0, batch.displacement);
    // The character pipeline retains a cleared shadow attachment even when
    // cascade rendering is disabled. Zero splits suppress texture reads.
    if (!view.shadowImageView) throw std::runtime_error("Granular surface requires the scene shadow view");
    bindings_.image(slot, 3, sun ? sun->atlas.view : view.shadowImageView, point_.get(),
                    VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    const auto& matrices = featureViewMatrices(board, camera, aspect);
    const Push push{matrices.viewProjection, pack(camera.position, static_cast<float>(frame.input.seconds)),
                    pack(sun ? sun->direction : sunDirection(board.require(universal::lighting)), settings.rippleScale),
                    {static_cast<float>(state.center[0]), static_cast<float>(state.center[1]),
                     static_cast<float>(cellsPerMeter), static_cast<float>(resolution)}};
    const auto indices = gpu.indices->import(graph, "granular.indices", true);
    const auto pass = layer_->scheduleIndexed(graph, res, projection.renderExtent, "granular.surface",
                                              bindings_.set(slot), push, indices, gpu.draws);
    const auto terrain = heights_->import(graph, "granular.bed");
    graph.use(pass, batch.field, RenderGraphUsage::GraphicsStorage, false);
    graph.use(pass, gpu.parameters->import(graph, "granular.view", true), RenderGraphUsage::GraphicsStorage, false);
    graph.use(pass, terrain, RenderGraphUsage::VertexStorage, false);
    graph.use(pass, res.shadow, RenderGraphUsage::Sampled, false);

    if (settings.spray <= 0.F && (settings.driftDensity <= 0.F || settings.windSpeedMetersPerSecond <= 0.F))
        return;
    if (!spray_) spray_ = std::make_unique<SprayDraw>(device, heights_->value());
    const auto right = internal::normalize(internal::cross(forward, camera.up));
    const float angle = settings.windDirectionDegrees * .01745329252F;
    const Vec4 wind{std::cos(angle), std::sin(angle), settings.windSpeedMetersPerSecond, settings.driftDensity};
    SprayView particles{matrices.viewProjection, pack(right, camera.nearPlane),
                        pack(internal::cross(right, forward), 0), chart_, push.sun, push.eye, wind,
                        {19, 12, 0, 0}, batch.spray.events()};
    spray_->draw(graph, device, view, current, point_, particles, batch.spray.count(),
                 {pack(settings.lightColor, settings.spray), params.shade}, terrain);
}
} // namespace azurerender::granular
