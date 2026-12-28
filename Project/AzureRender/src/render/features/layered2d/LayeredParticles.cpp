#include "render/features/layered2d/LayeredParticles.hpp"
#include "render/RenderContext.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace azurerender {
namespace {
using Vec4 = std::array<float, 4>;
struct Emitter {
    Vec4 range, flow, area, tint;
};
struct Particle {
    Vec4 pose, spin, tint;
};
static_assert(sizeof(Emitter) == 64 && sizeof(Particle) == 48);
constexpr auto storage = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
constexpr auto compute = VK_SHADER_STAGE_COMPUTE_BIT;
constexpr auto vertex = VK_SHADER_STAGE_VERTEX_BIT;
} // namespace

LayeredParticles::LayeredParticles(const RenderContext& context, VkRenderPass pass, unsigned slots,
                                   const Layered2DScene& scene)
    : backend_(*context.rhi), frames_(slots),
      simulation_(backend_, {{0, storage, 1, compute}, {1, storage, 1, compute}}, slots, {}),
      geometry_(backend_, {{0, storage, 1, vertex}}, slots, {vertex, sizeof(Vec4)}),
      advance_(backend_, context.shaderDirectory + "/layered_particles.comp.spv", simulation_.layout(), 1) {
    const auto& emitters = scene.particles;
    if (emitters.empty() || emitters.size() > 16) throw std::invalid_argument("Invalid 2D emitter count");
    unsigned count = 0;
    for (const auto& item : emitters) {
        if (!item.count || item.count > 1024 || item.count > 4096 - count)
            throw std::invalid_argument("Invalid 2D particle budget");
        count += item.count;
    }
    for (unsigned i = 0; i < slots; ++i) {
        auto& slot = frames_[i];
        slot.emitters = std::make_unique<FeatureBuffer>(backend_.allocator(), sizeof(Emitter) * emitters.size(), true);
        slot.particles = std::make_unique<FeatureBuffer>(backend_.allocator(), sizeof(Particle) * count, false);
        simulation_.buffer(i, 0, slot.emitters->value());
        simulation_.buffer(i, 1, slot.particles->value());
        geometry_.buffer(i, 0, slot.particles->value());
    }
    rhi::ScopedShaderModule vs(backend_, readBinaryFile(context.shaderDirectory + "/layered_particles.vert.spv"));
    rhi::ScopedShaderModule fs(backend_, readBinaryFile(context.shaderDirectory + "/layered_particles.frag.spv"));
    rhi::GraphicsPipelineDesc desc;
    desc.renderPass = pass;
    desc.layout = geometry_.layout();
    desc.colorAttachmentCount = 1;
    desc.cullMode = VK_CULL_MODE_NONE;
    desc.depthTest = desc.depthWrite = false;
    desc.vertexShader = vs.get();
    desc.fragmentShader = fs.get();
    desc.alphaBlend = desc.premultipliedAlpha = true;
    pipeline_ = backend_.createGraphicsPipeline(desc);
}

LayeredParticles::~LayeredParticles() {
    if (pipeline_) backend_.destroyPipeline(pipeline_);
}

LayeredParticles::Frame LayeredParticles::simulate(RenderGraph& graph, unsigned index, const Layered2DScene& scene,
                                                  const Layered2DState& state, float seconds, bool outgoing) {
    Frame frame;
    const auto& slot = frames_.at(index);
    std::array<Emitter, 16> active{};
    unsigned first = 0, most = 0, rows = 0, matched = 0;
    for (const auto& item : scene.particles) {
        float opacity = item.tint[3];
        if (const auto found = state.particleOpacity.find(item.id); found != state.particleOpacity.end()) {
            opacity = found->second;
            if (!std::isfinite(opacity) || opacity < 0 || opacity > 1)
                throw std::invalid_argument("Invalid particle opacity: " + item.id);
            ++matched;
        }
        if (!opacity) continue;
        const auto camera = [&](unsigned axis) {
            return (state.camera[axis] + scene.camera[axis]) * item.parallax +
                   (item.depth - state.projection[2]) * state.projection[axis];
        };
        active[rows++] = {{float(first), float(item.count), float(item.kind), float(item.seed)},
                          {item.speed, item.wind, item.size, seconds},
                          {scene.size[0], scene.size[1], camera(0), camera(1)},
                          {item.tint[0], item.tint[1], item.tint[2], opacity}};
        frame.batches.push_back({item.depth, first, item.count});
        most = std::max(most, item.count);
        first += item.count;
    }
    if (matched != state.particleOpacity.size()) throw std::invalid_argument("Unknown 2D particle emitter");
    if (!rows) return frame;
    const auto& mapped = slot.emitters->value();
    if (!mapped.mapped) throw std::runtime_error("2D emitter data is not mapped");
    std::memcpy(mapped.mapped, active.data(), rows * sizeof(Emitter));
    backend_.allocator().flush(mapped, 0, rows * sizeof(Emitter));
    const auto source = slot.emitters->import(graph, outgoing ? "layered-2d-old-emitters" : "layered-2d-emitters", true);
    frame.vertices = slot.particles->import(graph, outgoing ? "layered-2d-old-instances" : "layered-2d-instances");
    const auto pass = graph.addCommandPass(outgoing ? "layered-2d-previous-particles" : "layered-2d-particles",
        [this, index, most, rows](rhi::ICommandRecorder& commands) {
            advance_.dispatchNoPush(commands, 0, simulation_.set(index), (most + 63) / 64, rows);
        });
    graph.use(pass, source, RenderGraphUsage::Storage, false);
    graph.use(pass, *frame.vertices, RenderGraphUsage::Storage, true);
    return frame;
}

void LayeredParticles::record(rhi::ICommandRecorder& commands, unsigned index, const Batch& batch,
                              float clipX, float clipY) const {
    const Vec4 push{clipX, clipY, static_cast<float>(batch.first), 0};
    commands.bindPipeline(pipeline_);
    commands.bindDescriptorSet(geometry_.layout(), geometry_.set(index));
    commands.pushConstants(geometry_.layout(), vertex, 0, &push, sizeof(push));
    commands.draw(6 * batch.count);
}
} // namespace azurerender
