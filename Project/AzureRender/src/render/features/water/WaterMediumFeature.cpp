#include "render/features/water/WaterMediumFeature.hpp"
#include "render/features/water/WaterInterface.hpp"
#include "render/features/water/BlueNoise.hpp"
#include "render/features/EnvironmentLighting.hpp"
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
        if (settings_.boundedByOcean) board.publish(requestCloudBackground, true);
        if (settings_.spotScatter>0.F || settings_.snowDensity>0.F ||
            ((settings_.sunScatter>0.F || settings_.causticStrength>0.F) && settings_.volumeShadows))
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
        constexpr auto sampled = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        const std::vector<rhi::DescriptorBindingDesc> resolveFields{
            {0,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,fs | VK_SHADER_STAGE_VERTEX_BIT},
            {1,sampled,1,fs},{2,sampled,1,fs},{3,sampled,1,fs},{4,sampled,1,fs},
            {5,sampled,1,fs},{6,sampled,1,fs},{7,sampled,1,fs},{8,sampled,1,fs},
            {9,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,fs},{10,sampled,1,fs}};
        const auto& mask = water::blueNoise();
        noise_ = std::make_unique<FeatureBuffer>(*context.allocator,sizeof(mask),true);
        std::memcpy(noise_->value().mapped,mask.data(),sizeof(mask));
        context.allocator->flush(noise_->value(),0,sizeof(mask));
        point_ = std::make_unique<FeatureSampler>(gpu, VK_FILTER_NEAREST);
        linear_ = std::make_unique<FeatureSampler>(gpu, VK_FILTER_LINEAR);
        repeat_ = std::make_unique<FeatureSampler>(gpu, VK_FILTER_LINEAR, true);
        pathSets_ = std::make_unique<FeatureBindings>(gpu, pathFields, count, rhi::PushConstantRangeDesc{});
        resolveSets_ = std::make_unique<FeatureBindings>(gpu, resolveFields, count,
                                                       rhi::PushConstantRangeDesc{fs, sizeof(unsigned)});
        frames_.resize(count);
        for (unsigned i = 0; i < count; ++i) {
            frames_[i] = std::make_unique<FeatureBuffer>(*context.allocator, sizeof(Parameters), true);
            pathSets_->buffer(i, 0, frames_[i]->value());
            resolveSets_->buffer(i, 0, frames_[i]->value());
            resolveSets_->buffer(i, 9, noise_->value());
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
                  {computeWrite,fragmentRead | computeRead});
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
    const auto lights = water::Lighting::read(board,camera_,s);
    if (lights.missingShadow && !missingShadow_)
        RuntimeDiagnostics::instance().print("render","Volumetric spot disabled: active light has no shadow page");
    missingShadow_ = lights.missingShadow;
    const bool showSnow = (s.diagnostic == 0 || s.diagnostic == 7) && s.snowDensity > 0 && s.snowBrightness > 0;
    const bool focus = waves && lights.block.direction[1] > 0 && s.causticStrength > 0 &&
                       (s.diagnostic == 0 || s.diagnostic >= 5);
    const Parameters parameters{
        matrices.inverseViewProjection, ocean::makeGerstnerWaves(ocean_),
        pack(camera_.position, ocean_.waterLevelMeters),
        {waves ? float(waves->cascades) : 0.F, seconds_, ocean_.waveHeightMeters,
         camera_.projection == CameraProjectionKind::Orthographic ? 1.F : 0.F},
        waves ? waves->lengths : Vec4{}, pack(s.absorptionPerMeter, s.maxDistanceMeters),
        pack(s.scatteringPerMeter, s.refractiveIndex), pack(s.ambientRadiance, float(s.diagnostic)),
        {s.heightFalloff,s.referenceHeightMeters,0,0},pack(s.volumeCenter,s.volumeDensity),pack(s.volumeRadii,0),
        matrices.viewProjection,{focus ? s.causticStrength : 0.F,s.causticDepthMeters,s.spotScatter,s.snowBrightness},
        pack(s.driftMetersPerSecond,s.snowDensity),{s.wideGlow,s.defocusPixels,s.focusDistanceMeters,s.vignette},
        {float(size.width),float(size.height),0,0},lights.block};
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

    std::optional<FeatureImageBinding> caustics, glow;
    if (focus) {
        if (!flux_) flux_=std::make_unique<water::CausticMap>();
        caustics=flux_->schedule(graph,context,*waves,frame,buffer);
    }
    const auto* map = caustics ? &*caustics : nullptr;
    const auto ranks=noise_->import(graph,"water.noise",true);
    if (!scatter_) scatter_=std::make_unique<water::VolumeScatter>();
    const auto inscatter=scatter_->schedule(graph,context,lights,map,s,frame,buffer,endpoints,*noise_,ranks);
    const unsigned scale = inscatter ? (s.fullResolution ? 1u : 2u) : 0u;
    if (s.wideGlow>0 && s.diagnostic==0) {
        if (!glow_) glow_=std::make_unique<water::WideGlow>();
        glow=glow_->schedule(graph,context,frame,buffer,endpoints,inscatter ? &*inscatter : nullptr,scale);
    }
    resolveSets_->sampled(slot,1,endpoints,*linear_);
    resolveSets_->sampled(slot,2,inscatter ? *inscatter : endpoints,*point_);
    lights.bind(*resolveSets_,slot,endpoints,map,*point_,*linear_);
    resolveSets_->sampled(slot,8,glow ? *glow : endpoints,*linear_);
    resolveSets_->screen(slot,10,graph,res.depth,*point_,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    const auto composite = resolve_->schedule(graph,res,size,"water.resolve",resolveSets_->set(slot),scale);
    graph.use(composite,buffer,RenderGraphUsage::FragmentStorage,false);
    graph.use(composite,ranks,RenderGraphUsage::FragmentStorage,false);
    graph.use(composite,endpoints.resource,RenderGraphUsage::Sampled,false);
    graph.use(composite,res.depth,RenderGraphUsage::Sampled,false);
    if (inscatter) graph.use(composite,inscatter->resource,RenderGraphUsage::Sampled,false);
    if (glow) graph.use(composite,glow->resource,RenderGraphUsage::Sampled,false);
    lights.use(graph,composite,map,RenderGraphUsage::Sampled);
    if (showSnow) {
        if (!snow_) snow_=std::make_unique<FeatureColorPass>(context,"water_snow.vert","water_snow.frag",
                                                            resolveSets_->layout(),false);
        constexpr unsigned vertices = 40*40*40*3;
        const auto snow=snow_->schedule(graph,res,size,"water.snow",resolveSets_->set(slot),scale,vertices);
        graph.use(snow,buffer,RenderGraphUsage::GraphicsStorage,false);
        graph.use(snow,endpoints.resource,RenderGraphUsage::Sampled,false);
        lights.use(graph,snow,map,RenderGraphUsage::Sampled);
    }
}

void WaterMediumFeature::resize(const RenderContext&) {
    snow_.reset();
    resolve_.reset();
    if (scatter_) scatter_->resize();
    if (resolveSets_) resolveSets_->invalidateTargets();
    if (pathSets_) pathSets_->invalidateTargets();
}

void WaterMediumFeature::detach(const RenderContext&) noexcept {
    snow_.reset();
    glow_.reset();
    flux_.reset();
    resolve_.reset();
    scatter_.reset();
    path_.reset();
    resolveSets_.reset();
    pathSets_.reset();
    point_.reset();
    noise_.reset();
    linear_.reset();
    repeat_.reset();
    endpoints_.reset();
    frames_.clear();
    active_ = missingReported_ = missingShadow_ = false;
}
} // namespace azurerender
