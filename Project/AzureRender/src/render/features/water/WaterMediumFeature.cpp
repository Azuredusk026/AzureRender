#include "render/features/water/WaterMediumFeature.hpp"
#include "render/features/water/WaterInterface.hpp"
#include "render/features/EnvironmentSelection.hpp"
#include "render/features/VolumeLighting.hpp"
#include "render/features/FeatureViewMatrices.hpp"
#include "render/features/ocean/FftOceanFeature.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"

#include <cstring>

namespace azurerender {
namespace {
std::array<float,4> pack(const std::array<float,3>& rgb, float last) {
    return {rgb[0], rgb[1], rgb[2], last};
}
}

void WaterMediumFeature::prepare(const SceneFrameData& frame) {
    const auto* node = selectEnvironmentComponent(frame.sceneSnapshot.get(), settings_);
    active_ = node != nullptr;
    if (!active_) return;
    const auto* surface = selectEnvironmentComponent(frame.sceneSnapshot.get(), ocean_);
    if (settings_.boundedByOcean && surface != node) {
        missingOcean();
        return;
    }
    camera_ = frame.camera.view;
    seconds_ = static_cast<float>(frame.simulationPresentationSeconds.value_or(frame.timeSeconds));
}

void WaterMediumFeature::missingOcean() {
    if (!missingReported_)
        RuntimeDiagnostics::instance().print("render", "Water medium requires the active ocean on the same node");
    missingReported_ = true;
    active_ = false;
}

void WaterMediumFeature::declareStagePasses(RenderFeatureStage phase, RenderGraph& graph,
                                             const SceneGraphResources& res, const RenderContext& context,
                                             RenderGraphBlackboard& board) {
    if (!active_ || !context.renderExtent.width || !context.renderExtent.height) return;
    if (phase == RenderFeatureStage::ComputePrepass) {
        if (settings_.spotScatter>0.F || (settings_.sunScatter>0.F && settings_.volumeShadows))
            board.publish(requestVolumeLighting,true);
    } else if (phase == RenderFeatureStage::OpaqueScene) {
        if (settings_.boundedByOcean) {
            if (!board.find(oceanWaves)) return missingOcean();
            board.publish(water::interfaceOptics, settings_);
        }
        missingReported_ = false;
    } else if (phase == stage()) {
        declarePasses(graph, res, context, board);
    }
}

void WaterMediumFeature::ensureResources(const RenderContext& context) {
    auto& gpu = *context.rhi;
    const unsigned count = context.maxFramesInFlight;
    if (!path_) {
        constexpr auto cs = VK_SHADER_STAGE_COMPUTE_BIT;
        constexpr auto fs = VK_SHADER_STAGE_FRAGMENT_BIT;
        const std::vector<rhi::DescriptorBindingDesc> pathFields{
            {0,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,cs},
            {1,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,cs},
            {2,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,cs},
            {3,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,cs},
            {4,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,cs},
            {5,VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1,cs}};
        const std::vector<rhi::DescriptorBindingDesc> resolveFields{
            {0,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,fs},
            {1,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,fs},
            {2,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,fs}};
        point_ = std::make_unique<FeatureSampler>(gpu, VK_FILTER_NEAREST);
        repeat_ = std::make_unique<FeatureSampler>(gpu, VK_FILTER_LINEAR, true);
        pathSets_ = std::make_unique<FeatureBindings>(gpu, pathFields, count, rhi::PushConstantRangeDesc{});
        resolveSets_ = std::make_unique<FeatureBindings>(gpu, resolveFields, count,
                                                       rhi::PushConstantRangeDesc{fs, sizeof(unsigned)});
        frames_.resize(count);
        for (unsigned i = 0; i < count; ++i) {
            frames_[i] = std::make_unique<FeatureBuffer>(*context.allocator, sizeof(Parameters), true);
            pathSets_->buffer(i, 0, frames_[i]->value());
            resolveSets_->buffer(i, 0, frames_[i]->value());
        }
        path_ = std::make_unique<FeatureComputeKernel>(gpu, context.shaderDirectory+"/water_path.comp.spv",
                                                      pathSets_->layout(), 1);
    }
    if (!resolve_) resolve_ = std::make_unique<FeatureColorPass>(context, "fullscreen_triangle.vert",
                                            "water_resolve.frag", resolveSets_->layout(), false);
    using namespace textureUse;
    const VkExtent3D size{context.renderExtent.width,context.renderExtent.height,1};
    FeatureTextureBatch batch(gpu);
    if (!endpoints_ || !endpoints_->matches(size))
        batch.add(endpoints_, VK_IMAGE_VIEW_TYPE_2D, size, VK_FORMAT_R16G16B16A16_SFLOAT, 1, 1,
                  {computeWrite,fragmentRead});
    batch.commit();
}

void WaterMediumFeature::declarePasses(RenderGraph& graph, const SceneGraphResources& res,
                                      const RenderContext& context, RenderGraphBlackboard& board) {
    if (!active_ || !context.renderExtent.width || !context.renderExtent.height) return;
    const auto* waves = settings_.boundedByOcean ? board.find(oceanWaves) : nullptr;
    const auto* crossing = settings_.boundedByOcean ? board.find(water::firstCrossing) : nullptr;
    const auto* lens = settings_.boundedByOcean ? board.find(water::lensSide) : nullptr;
    if (settings_.boundedByOcean && (!waves || !crossing || !lens)) return missingOcean();
    ensureResources(context);
    const auto size = context.renderExtent;
    const auto slot = context.currentFrame;
    const auto& matrices = featureViewMatrices(board, camera_, float(size.width)/size.height);
    const auto& s = settings_;
    const Parameters parameters{
        matrices.inverseViewProjection, ocean::makeGerstnerWaves(ocean_),
        pack(camera_.position, ocean_.waterLevelMeters),
        {waves ? float(waves->cascades) : 0.F, seconds_, ocean_.waveHeightMeters,
         camera_.projection == CameraProjectionKind::Orthographic ? 1.F : 0.F},
        waves ? waves->lengths : Vec4{}, pack(s.absorptionPerMeter, s.maxDistanceMeters),
        pack(s.scatteringPerMeter, s.refractiveIndex), pack(s.ambientRadiance, float(s.diagnostic)),
        {s.heightFalloff,s.referenceHeightMeters,0,0},pack(s.volumeCenter,s.volumeDensity),pack(s.volumeRadii,0)};
    const auto& frame = *frames_.at(slot);
    std::memcpy(frame.value().mapped, &parameters, sizeof(parameters));
    context.allocator->flush(frame.value(),0,sizeof(parameters));
    const auto buffer = frame.import(graph, "water.parameters", true);
    const auto endpoints = endpoints_->import(graph, "water.endpoints");
    constexpr auto sampled = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    pathSets_->screen(slot,1,graph,res.depth,*point_,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    pathSets_->screen(slot,2,graph,res.color,*point_,sampled);
    if (crossing) pathSets_->sampled(slot,3,*crossing,*point_);
    else pathSets_->screen(slot,3,graph,res.color,*point_,sampled);
    if (lens) pathSets_->sampled(slot,4,*lens,*repeat_);
    else pathSets_->screen(slot,4,graph,res.color,*point_,sampled);
    pathSets_->storage(slot,5,endpoints);
    const auto path = graph.addCommandPass("water.path", [this,slot,size](auto& cmd) {
        path_->dispatchNoPush(cmd,0,pathSets_->set(slot),(size.width+7)/8,(size.height+7)/8);
    });
    graph.use(path,buffer,RenderGraphUsage::Storage,false);
    graph.use(path,res.depth,RenderGraphUsage::ComputeSampled,false);
    graph.use(path,res.color,RenderGraphUsage::ComputeSampled,false);
    if (crossing) graph.use(path,crossing->resource,RenderGraphUsage::ComputeSampled,false);
    if (lens) graph.use(path,lens->resource,RenderGraphUsage::ComputeSampled,false);
    graph.use(path,endpoints.resource,RenderGraphUsage::Storage,true);

    if (!scatter_) scatter_=std::make_unique<water::VolumeScatter>();
    const auto inscatter=scatter_->schedule(graph,context,board,camera_,s,frame,buffer,endpoints);
    resolveSets_->sampled(slot,1,endpoints,*point_);
    resolveSets_->sampled(slot,2,inscatter ? *inscatter : endpoints,*point_);
    const unsigned scale = inscatter ? (s.fullResolution ? 1u : 2u) : 0u;
    const auto composite = resolve_->schedule(graph,res,size,"water.resolve",resolveSets_->set(slot),scale);
    graph.use(composite,buffer,RenderGraphUsage::FragmentStorage,false);
    graph.use(composite,endpoints.resource,RenderGraphUsage::Sampled,false);
    if (inscatter) graph.use(composite,inscatter->resource,RenderGraphUsage::Sampled,false);
}

void WaterMediumFeature::resize(const RenderContext&) {
    resolve_.reset();
    if (scatter_) scatter_->resize();
    if (resolveSets_) resolveSets_->invalidateTargets();
    if (pathSets_) pathSets_->invalidateTargets();
}

void WaterMediumFeature::detach(const RenderContext&) noexcept {
    resolve_.reset();
    scatter_.reset();
    path_.reset();
    resolveSets_.reset();
    pathSets_.reset();
    point_.reset();
    repeat_.reset();
    endpoints_.reset();
    frames_.clear();
    active_ = missingReported_ = false;
}
} // namespace azurerender
