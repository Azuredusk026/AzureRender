#include "render/features/EnvironmentSelection.hpp"
#include "render/features/ocean/OceanViewSettings.hpp"
#include "render/FeatureSettingsBag.hpp"
#include "render/RenderSettings.hpp"
#include "render/features/ocean/OceanSpectrum.hpp"
#include "scene/ShorelineComponent.hpp"
#include "render/features/ocean/FftOceanFeature.hpp"
#include "render/features/ocean/ShoreTransport.hpp"
#include "render/features/ocean/GaussianNoise.hpp"
#include "render/features/ocean/FoamTexture.hpp"
#include <algorithm>
#include <cstring>
#include <cmath>
#include <limits>
#include "render/features/EnvironmentLighting.hpp"
#include "render/features/water/WaterInterface.hpp"

namespace azurerender {
namespace {
constexpr unsigned maxCascades = 4;
constexpr unsigned cells = 320;
constexpr std::uint32_t gridIndexCount = cells * cells * 6;

std::unique_ptr<FeatureBuffer> makeGridIndices(const RenderContext& context) {
    constexpr VkDeviceSize bytes = gridIndexCount * sizeof(std::uint32_t);
    constexpr std::uint32_t stride = cells + 1;
    auto& allocator = *context.allocator;
    FeatureBuffer staging(allocator, bytes, true, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    auto* out = static_cast<std::uint32_t*>(staging.value().mapped);
    if (!out) throw std::runtime_error("Ocean grid staging buffer is not mapped");
    for (std::uint32_t y = 0; y < cells; ++y) {
        for (std::uint32_t x = 0; x < cells; ++x) {
            const auto a = y * stride + x;
            const auto b = a + stride;
            *out++ = a;
            *out++ = a + 1;
            *out++ = b;
            *out++ = a + 1;
            *out++ = b + 1;
            *out++ = b;
        }
    }
    allocator.flush(staging.value(), 0, bytes);
    auto indices = std::make_unique<FeatureBuffer>(allocator, bytes, false,
        VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    context.rhi->copyBuffer(staging.value(), indices->value(), bytes);
    return indices;
}

// Relative motion over the displaced material chart, in metres per second.
float foamDrift(float windSpeed) {
    return std::clamp(.028F*windSpeed,0.F,.60F);
}

float foamRetention(float elapsed, float lifetime) {
    if (lifetime == 0.F) return 0.F;
    // A subnormal lifetime can overflow a float quotient even for a one-second step.
    if (lifetime < std::numeric_limits<float>::min())
        return static_cast<float>(std::exp(-static_cast<double>(elapsed) / lifetime));
    return std::exp(-elapsed / lifetime);
}
}
FftOceanFeature::FftOceanFeature(unsigned resolution) : size_(resolution) {}
FftOceanFeature::~FftOceanFeature() = default;

void FftOceanFeature::attach(const RenderContext& context) {
    if (size_<2 || size_>256 || (size_&(size_-1))) throw std::invalid_argument("Ocean FFT requires a power-of-two grid of 2 to 256");
    auto indices = makeGridIndices(context);
    const auto elements=size_*size_*maxCascades;
    auto& allocator=*context.allocator;
    const auto slots=context.maxFramesInFlight;
    using namespace textureUse;
    FeatureTextureBatch batch(*context.rhi);
    batch.add(fallback_, VK_IMAGE_VIEW_TYPE_2D, {1, 1, 1}, VK_FORMAT_R16G16B16A16_SFLOAT, 1, 1,
              {fragmentRead, fragmentRead});
    seeds_.resize(slots);
    for(unsigned i=0;i<slots;++i)surfaceParameters_.push_back(std::make_unique<FeatureBuffer>(allocator,sizeof(SurfaceParameters),true));
    for (unsigned i=0;i<slots;++i) noise_.push_back(std::make_unique<FeatureBuffer>(allocator,elements*2*sizeof(float),true));
    coefficients_=std::make_unique<FeatureBuffer>(allocator,elements*4*sizeof(float),false);
    roots_=std::make_unique<FeatureBuffer>(allocator,size_*sizeof(float),false);
    const VkExtent3D grid{size_, size_, 1};
    for (auto* target : {&frequencies_, &rows_})
        batch.add(*target, VK_IMAGE_VIEW_TYPE_2D_ARRAY, grid, VK_FORMAT_R32G32_SFLOAT, 4 * maxCascades);
    unsigned levels = 1;
    while (levels < 6 && (1u << levels) <= size_) ++levels;
    for (auto* target : {&normals_, &otherNormals_})
        batch.add(*target, VK_IMAGE_VIEW_TYPE_2D_ARRAY, grid, VK_FORMAT_R16G16B16A16_SFLOAT, maxCascades, levels,
                  {computeRead | computeWrite, fragmentRead | copySource});
    batch.add(displacement_, VK_IMAGE_VIEW_TYPE_2D_ARRAY, grid, VK_FORMAT_R32G32B32A32_SFLOAT, maxCascades, 1,
              {computeWrite, computeRead | vertexRead | copySource});
    batch.commit();

    if (levels > 1) {
        const std::vector<rhi::DescriptorBindingDesc> mipFields{
            {0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT},
            {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT}};
        // Each normal history image needs a descriptor set for every adjacent mip pair.
        constexpr unsigned normalHistoryCount = 2;
        mipBindings_ = std::make_unique<FeatureBindings>(
            *context.rhi, mipFields, normalHistoryCount * (levels - 1), rhi::PushConstantRangeDesc{});

        unsigned set = 0;
        for (auto* target : {otherNormals_.get(), normals_.get()}) {
            for (unsigned level = 1; level < levels; ++level, ++set) {
                mipBindings_->image(set, 0, target->mipView(level - 1));
                mipBindings_->image(set, 1, target->mipView(level));
            }
        }
        mipKernel_ = std::make_unique<FeatureComputeKernel>(
            *context.rhi, context.shaderDirectory + "/ocean_normal_mip.comp.spv", mipBindings_->layout(), 1);
    }

    constexpr unsigned fftBufferCount = 3;
    constexpr unsigned fftBindingCount = 8;
    std::vector<rhi::DescriptorBindingDesc> bindings;
    for (unsigned i = 0; i < fftBindingCount; ++i) {
        bindings.push_back({i, i < fftBufferCount ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                            1, VK_SHADER_STAGE_COMPUTE_BIT});
    }
    computeBindings_ = std::make_unique<FeatureBindings>(
        *context.rhi, std::move(bindings), slots,
        rhi::PushConstantRangeDesc{VK_SHADER_STAGE_COMPUTE_BIT, sizeof(SpectrumPush)});

    // Bindings 6 and 7 follow the current and previous foam images at dispatch.
    for (unsigned i = 0; i < slots; ++i) {
        computeBindings_->buffer(i, 0, noise_[i]->value());
        computeBindings_->buffer(i, 1, coefficients_->value());
        computeBindings_->buffer(i, 2, roots_->value());
        computeBindings_->image(i, 3, frequencies_->view());
        computeBindings_->image(i, 4, rows_->view());
        computeBindings_->image(i, 5, displacement_->view());
    }
    fft_ = std::make_unique<FeatureComputeKernel>(
        *context.rhi, context.shaderDirectory + "/ocean_fft.comp.spv", computeBindings_->layout(), 6);
    gridIndices_ = std::move(indices);
    configureFoam(context);
}

void FftOceanFeature::resize(const RenderContext& context) {
    surface_.reset();
    interfacePass_.reset();
    crossing_.reset();
    lensSide_.reset();
    if (lensBindings_) lensBindings_->invalidateTargets();
    if (depthBindings_) depthBindings_->invalidateTargets();
    configureFoam(context);
}

void FftOceanFeature::configureFoam(const RenderContext& context) {
    // A compute-only view has no water material. Renderable views may mount
    // or enable an ocean later, after the initial scene was attached.
    if (foamTextures_ || context.sceneColorFormat == VK_FORMAT_UNDEFINED) return;
    foamTextures_ = std::make_unique<SampledTextureCache>(*context.allocator, *context.rhi);
    OceanSurfaceComponent initial;
    if (selectEnvironmentComponent(&context.scene, initial)) prepareFoam();
}

void FftOceanFeature::prepareFoam() {
    SampledTextureUpload upload;
    upload.width = upload.height = ocean::foamResolution;
    upload.sampler.addressU = upload.sampler.addressV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    upload.sampler.maxAnisotropy = 4.F;
    // Publish only after the cache owns a complete image, mip chain and sampler.
    const auto binding = foamTextures_->acquire(ocean::makeFoamTexture(), upload);
    foamTextures_->seal();
    foamDetail_ = binding;
}

void FftOceanFeature::prepare(const SceneFrameData& frame) {
    const auto* ocean = selectEnvironmentComponent(frame.sceneSnapshot.get(), settings_);
    if (frame.renderSettings && frame.renderSettings->featureSettings)
        if (const auto* view = frame.renderSettings->featureSettings->find<OceanViewSettings>())
            view->apply(settings_);
    const auto* bed = ocean ? ocean->get<ShorelineComponent>() : nullptr;
    shore_ = {};
    bed_ = {};
    firstBend_ = {};
    secondBend_ = {};
    obstacleNodes_.clear();
    if (bed && bed->enabled) {
        shore_ = {bed->depthMeters, bed->foamStrength, bed->bottomVisibility, bed->swashPeriodSeconds};
        const float angle = bed->landwardDegrees * .01745329252F;
        bed_ = {std::cos(angle), std::sin(angle), bed->shorelineOffsetMeters, bed->beachGrade};
        auto packBend = [](const std::array<float, 3>& bend, float extra) {
            const float waveNumber = 6.283185307F / std::max(.5F, std::abs(bend[1]));
            return std::array<float, 4>{bend[0], waveNumber, bend[2], extra};
        };
        firstBend_ = packBend(bed->primaryBend, bed->runupMeters);
        secondBend_ = packBend(bed->secondaryBend, 0.F);
        if (bed->beachGrade > 0.F) {
            for (const auto& node : frame.sceneSnapshot->nodes) {
                if (!node.visible || !node.renderComponents) continue;
                const auto* obstacle = node.renderComponents->get<ShoreObstacleComponent>();
                if (obstacle && obstacle->enabled) obstacleNodes_.push_back(node.id);
            }
        }
    }
    settings_.cascadeCount = std::clamp<std::uint32_t>(settings_.cascadeCount, 1U, maxCascades);
    if (!std::isfinite(settings_.foamPersistence) || settings_.foamPersistence <= 0.F)
        settings_.foamPersistence = 0.F;
    seconds_ = static_cast<float>(frame.simulationPresentationSeconds.value_or(frame.timeSeconds));
    camera_ = frame.camera.view;
    // Includes the procedural default selected by an explicit FFT feature.
    if (settings_.enabled && foamTextures_ && !foamDetail_.view) prepareFoam();
}
void FftOceanFeature::declarePasses(RenderGraph& graph,const SceneGraphResources&,const RenderContext& context,RenderGraphBlackboard& board) {
    if(!settings_.enabled)return;
    const unsigned slot=context.currentFrame;
    if(seeds_.at(slot)!=settings_.seed){
        auto& buffer=noise_.at(slot)->value();
        auto* data=static_cast<std::array<float,2>*>(buffer.mapped);
        for(unsigned layer=0;layer<maxCascades;++layer){
            std::mt19937 random(settings_.seed+layer);
            for(unsigned i=0;i<size_*size_;++i){
                auto sample=ocean::gaussianNoise(random);
                *data++={float(sample.real()),float(sample.imag())};
            }
        }
        context.allocator->flush(buffer,0,buffer.size);
        seeds_[slot]=settings_.seed;
    }
    const float azimuth=settings_.windDirectionDegrees*.01745329252F;
    const float patch=settings_.patchLengthMeters;
    const std::array<float,4> lengths{patch,patch*(17.9F/4.3F),patch*(67.3F/4.3F),patch*(239.F/4.3F)};
    const ocean::SpectrumPropagation propagation{bed_[3] > 0.F};
    const float spectralTime = propagation.fftTime(seconds_);
    SpectrumPush push{size_,settings_.cascadeCount,settings_.patchLengthMeters,spectralTime,
        {settings_.windSpeedMetersPerSecond,azimuth,settings_.fetchMeters,settings_.peakEnhancement},
        {settings_.waterDepthMeters,settings_.secondarySwellWeight,settings_.secondaryDirectionDegrees*.01745329252F,settings_.shortWaveFadeMeters},
        {settings_.foamCoverage,settings_.foamThreshold,0,settings_.choppiness},lengths,{}};
    // A refracted wave train has less directional spread at a beach.
    // Keep the two configured swell bearings and their independent weights.
    push.transport[3] = propagation.directionalFloor();
    SpectrumKey key{push.patch,float(push.cascades),push.wind[0],push.wind[1],push.wind[2],push.wind[3],
                    push.sea[0],push.sea[1],push.sea[2],push.sea[3],push.transport[3]};
    const bool changed=!submittedKey_||*submittedKey_!=key||previousSeed_!=settings_.seed;
    const float dt=seconds_-previousTime_;
    if(!changed && dt>=0.F && dt<=1.F){
        push.hybrid[2] = foamRetention(dt, settings_.foamPersistence);
        const float distance=dt*foamDrift(settings_.windSpeedMetersPerSecond);
        push.transport={distance*std::cos(azimuth),distance*std::sin(azimuth),dt,push.transport[3]};
    }
    auto& current=previousFoam_?normals_:otherNormals_;auto& prior=previousFoam_?otherNormals_:normals_;
    computeBindings_->storage(slot, 6, current->baseMip());
    computeBindings_->storage(slot, 7, prior->baseMip());
    const auto noise=noise_[slot]->import(graph,"ocean.gaussian",true);
    const auto root=roots_->import(graph,"ocean.twiddle"),h0=coefficients_->import(graph,"ocean.h0");
    const auto freq=frequencies_->import(graph,"ocean.frequency"),rows=rows_->import(graph,"ocean.horizontal");
    const auto displacement=displacement_->import(graph,"ocean.displacement"),normals=current->import(graph,"ocean.normals-foam");
    const auto old=prior->import(graph,"ocean.prior-foam");
    const std::array<const char*,6> names{"ocean.twiddle","ocean.initial-jonswap","ocean.spectrum-evolution","ocean.stockham-horizontal","ocean.stockham-vertical","ocean.wave-integration"};
    auto schedule=[&](unsigned i,std::initializer_list<RenderGraph::ResourceId> inputs,std::initializer_list<RenderGraph::ResourceId> outputs){
        auto pass=graph.addCommandPass(names[i],[this,push,i,slot](auto& commands){
            fft_->dispatch(commands,i,computeBindings_->set(slot),push,1,i?push.n:1,i?push.cascades:1);
        });
        graph.setQueue(pass,RenderGraphQueue::AsyncCompute);
        for(auto id:inputs)graph.use(pass,id,RenderGraphUsage::Storage,false);
        for(auto id:outputs)graph.use(pass,id,RenderGraphUsage::Storage,true);
    };
    if(!submittedKey_)schedule(0,{},{root});
    if(changed)schedule(1,{noise},{h0});
    schedule(2,{h0},{freq.resource});
    schedule(3,{root,freq.resource},{rows.resource});
    schedule(4,{root,rows.resource},{freq.resource});
    schedule(5,{freq.resource,old.resource},{displacement.resource,normals.resource});
    const unsigned levels=current->mipLevels();
    if(levels>1){
        const unsigned firstSet=previousFoam_*(levels-1);
        auto mips=graph.addCommandPass("ocean.normal-mips",[this,levels,firstSet,image=current->image(),push](auto& commands){
            rhi::ImageBarrierDesc ready{};
            ready.image=image;
            ready.oldLayout=ready.newLayout=VK_IMAGE_LAYOUT_GENERAL;
            ready.srcStageMask=ready.dstStageMask=VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
            ready.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;
            ready.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
            ready.layerCount=push.cascades;
            for(unsigned level=1;level<levels;++level){
                ready.baseMipLevel=level-1;
                commands.imageBarrier(ready);
                const unsigned groups=((push.n>>level)+7)/8;
                mipKernel_->dispatchNoPush(commands,0,mipBindings_->set(firstSet+level-1),groups,groups,push.cascades);
            }
        });
        graph.setQueue(mips,RenderGraphQueue::AsyncCompute);
        graph.use(mips,normals.resource,RenderGraphUsage::Storage,true);
    }
    pendingKey_=key;
    board.publish(oceanWaves,OceanWaves{displacement,normals,push.lengths,push.cascades});
    if (bed_[3] > 0.F) {
        if (!transport_) transport_ = std::make_unique<ocean::ShoreTransport>(context);
        const float tangent = bed_[1] * camera_.position[0] - bed_[0] * camera_.position[2];
        board.publish(ocean::shoreField, transport_->schedule(graph, context, displacement, settings_,
            push.lengths, bed_, firstBend_, secondBend_, shore_, tangent, seconds_, changed, board, obstacleNodes_));
    }
}
void FftOceanFeature::declareStagePasses(RenderFeatureStage phase,RenderGraph& graph,const SceneGraphResources& res,
                                       const RenderContext& context,RenderGraphBlackboard& board) {
    if(phase==stage()){declarePasses(graph,res,context,board);return;}
    if (!context.renderExtent.width || !context.renderExtent.height) return;
    const auto* waves=board.find(oceanWaves);if(!waves)return;
    if (!foamDetail_.view) throw std::logic_error("Water surface requires a prepared foam texture");
    const auto* light=board.find(atmosphereLighting);
    const auto* shadow=board.find(cloudGroundShadow);
    const auto* reflection=board.find(cloudReflection);
    if (reflection && !canReuseAtmosphereLighting(reflection->usedAtmosphere,light)) reflection=nullptr;
    if(!drawBindings_){
        const auto both=VkShaderStageFlags(VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT);
        const std::vector<rhi::DescriptorBindingDesc> fields{{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_VERTEX_BIT},
            {1,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT},
            {2,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT},
            {3,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT},
            {4,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,both},{5,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT},
            {6,VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1,both},
            {7,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT},
            {8,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT},
            {9,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT},
            {10,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_VERTEX_BIT},
            {11,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT}};
        auto bindings = std::make_unique<FeatureBindings>(*context.rhi,fields,context.maxFramesInFlight,rhi::PushConstantRangeDesc{both,sizeof(SurfacePush)});
        repeat_=std::make_unique<FeatureSampler>(*context.rhi,VK_FILTER_LINEAR,true,true,8.F);
        clamp_=std::make_unique<FeatureSampler>(*context.rhi,VK_FILTER_LINEAR);
        // These bindings and the foam cache live for this view's entire attachment.
        for (unsigned i = 0; i < context.maxFramesInFlight; ++i) {
            bindings->buffer(i, 4, surfaceParameters_.at(i)->value());
            bindings->image(i, 9, foamDetail_.view, foamDetail_.sampler, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
        drawBindings_ = std::move(bindings);
    }
    if(!depthBindings_){
        const std::vector<rhi::DescriptorBindingDesc> bindings{
            {0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_COMPUTE_BIT},
            {1,VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1,VK_SHADER_STAGE_COMPUTE_BIT},
            {2,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_COMPUTE_BIT}};
        auto descriptors = std::make_unique<FeatureBindings>(*context.rhi,bindings,context.maxFramesInFlight,
            rhi::PushConstantRangeDesc{VK_SHADER_STAGE_COMPUTE_BIT,sizeof(unsigned)});
        nearest_=std::make_unique<FeatureSampler>(*context.rhi,VK_FILTER_NEAREST);
        depthKernel_=std::make_unique<FeatureComputeKernel>(*context.rhi,context.shaderDirectory+"/ocean_depth.comp.spv",descriptors->layout(),1);
        depthBindings_ = std::move(descriptors);
    }
    const VkExtent3D extent{context.renderExtent.width,context.renderExtent.height,1};
    if (!depthSnapshot_ || !depthSnapshot_->matches(extent) || !fallbackVolume_) {
        using namespace textureUse;
        FeatureTextureBatch batch(*context.rhi);
        if (!depthSnapshot_ || !depthSnapshot_->matches(extent))
            batch.add(depthSnapshot_, VK_IMAGE_VIEW_TYPE_2D, extent, VK_FORMAT_R32G32_SFLOAT, 1, 1,
                      {computeWrite, vertexRead | fragmentRead});
        if (!fallbackVolume_)
            batch.add(fallbackVolume_, VK_IMAGE_VIEW_TYPE_3D, {1, 1, 1}, VK_FORMAT_R16G16B16A16_SFLOAT, 1, 1,
                      {fragmentRead, fragmentRead});
        batch.commit();
    }
    const auto* medium = board.find(water::interfaceOptics);
    std::optional<FeatureImageBinding> visibleCrossing;
    if (medium) {
        if (!crossing_ || !crossing_->matches(extent)) {
            interfacePass_.reset();
            FeatureTextureBatch batch(*context.rhi);
            batch.add(crossing_, VK_IMAGE_VIEW_TYPE_2D, extent, water::interfaceFormat, 1, 1,
                      {textureUse::colorWrite,textureUse::computeRead});
            batch.commit();
        }
        if (!interfacePass_) interfacePass_ = std::make_unique<FeatureColorPass>(
            context,"ocean_interface.vert","ocean_interface.frag",drawBindings_->layout(),true,
            rhi::PrimaryColorBlend::Alpha,water::interfaceFormat);
        visibleCrossing = crossing_->import(graph,"ocean.first-crossing");
        board.publish(water::firstCrossing, *visibleCrossing);
    } else if (!surface_) {
        surface_ = std::make_unique<FeatureColorPass>(
            context,"ocean_surface.vert","ocean_surface.frag",drawBindings_->layout(),true);
    }
    const unsigned slot=context.currentFrame;
    const auto opaque=depthSnapshot_->import(graph,"ocean.opaque-depth");
    depthBindings_->screen(slot, 0, graph, res.depth, *nearest_, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    depthBindings_->storage(slot, 1, opaque);
    depthBindings_->screen(slot, 2, graph, res.color, *nearest_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    auto copy=graph.addCommandPass("ocean.depth-snapshot",[this,extent,slot](auto& cmd){
        depthKernel_->dispatch(cmd,0,depthBindings_->set(slot),0u,(extent.width+7)/8,(extent.height+7)/8);
    });
    graph.use(copy,res.depth,RenderGraphUsage::ComputeSampled,false);
    graph.use(copy,res.color,RenderGraphUsage::ComputeSampled,false);
    graph.use(copy,opaque.resource,RenderGraphUsage::Storage,true);
    drawBindings_->storage(slot, 6, opaque);
    constexpr auto sampled = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    const auto fallback = fallback_->binding();
    drawBindings_->sampled(slot, 7, reflection ? reflection->radiance : fallback, *clamp_,
                           reflection ? sampled : VK_IMAGE_LAYOUT_GENERAL);
    drawBindings_->sampled(slot, 8, light ? light->transmittance : fallback, *nearest_,
                           light ? sampled : VK_IMAGE_LAYOUT_GENERAL);
    drawBindings_->sampled(slot, 0, waves->displacement, *repeat_);
    const auto* shoreField = board.find(ocean::shoreField);
    drawBindings_->sampled(slot, 10, shoreField ? shoreField->surface : waves->displacement, *clamp_);
    drawBindings_->sampled(slot, 1, waves->normalsFoam, *repeat_);
    drawBindings_->sampled(slot, 2, light ? light->skyView : fallback, *clamp_,
                           light ? sampled : VK_IMAGE_LAYOUT_GENERAL);
    drawBindings_->sampled(slot, 3, shadow ? static_cast<const FeatureImageBinding&>(*shadow) : fallback, *clamp_,
                           shadow ? sampled : VK_IMAGE_LAYOUT_GENERAL);
    const float aspect=float(context.renderExtent.width)/context.renderExtent.height;
    const auto& matrices=featureViewMatrices(board,camera_,aspect);
    const auto& rc=settings_.refractionColor;const auto& sc=settings_.scatteringColor;
    const float angle=settings_.windDirectionDegrees*.01745329252F;
    const auto shadowOffset=shadow?shadow->groundToCloudOffsetXZ():std::array<float,2>{};
    SurfaceParameters parameters{matrices.inverseViewProjection,ocean::makeGerstnerWaves(settings_),
        {settings_.absorptionDistance,settings_.waterDepthMeters,settings_.waveHeightMeters,seconds_},
        {rc[0],rc[1],rc[2],settings_.surfaceRoughness},
        {sc[0],sc[1],sc[2],settings_.skyReflectionStrength},
        {settings_.heightScattering,settings_.displacementScattering,settings_.directLightTipScattering,settings_.directLightBodyScattering},
        light?light->fog:std::array<float,4>{26.F,104.F,500.F,.65F},
        {shadow?shadow->heightMeters:1200.F,light?light->fogTint[0]:1.F,light?light->fogTint[1]:1.F,light?light->fogTint[2]:1.F},waves->lengths,
        {std::cos(angle),std::sin(angle),float(context.renderExtent.width),float(context.renderExtent.height)},
        {reflection?1.F:0.F,shadowOffset[0],shadowOffset[1],foamDrift(settings_.windSpeedMetersPerSecond)},
        {settings_.foamCoverage,settings_.foamPersistence,settings_.foamLaceScale,settings_.contactFoamStrength},
        reflection?reflection->currentWorldToPriorClip:matrices.viewProjection,
        light?light->planetRadiusAndHeight:std::array<float,2>{},{},shore_,bed_,firstBend_,secondBend_,
        shoreField ? shoreField->grid : std::array<float,4>{}};
    if (shoreField) parameters.secondBend[3] = shoreField->width;
    if (medium) {
        for (unsigned i = 0; i < 3; ++i) {
            const auto sigma = medium->absorptionPerMeter[i] + medium->scatteringPerMeter[i];
            parameters.extinctionAndIor[i] = sigma;
            parameters.indirectAndRange[i] = medium->ambientRadiance[i] * medium->scatteringPerMeter[i] /
                                             std::max(sigma,1e-8F);
            parameters.region[i] = medium->volumeCenter[i];
            parameters.radii[i] = medium->volumeRadii[i];
        }
        parameters.layer = {medium->heightFalloff,medium->referenceHeightMeters,medium->windowSlopeScale,0};
        parameters.region[3] = medium->volumeDensity;
        parameters.extinctionAndIor[3] = medium->refractiveIndex;
        parameters.indirectAndRange[3] = medium->maxDistanceMeters;
    }
    const auto& buffer=surfaceParameters_.at(slot)->value();
    std::memcpy(buffer.mapped,&parameters,sizeof(parameters));context.allocator->flush(buffer,0,sizeof(parameters));
    drawBindings_->sampled(slot, 5, light ? light->aerialPerspective : fallbackVolume_->binding(), *clamp_,
                           light ? sampled : VK_IMAGE_LAYOUT_GENERAL);
    auto sun=light?light->sunDirection:std::array<float,3>{.4F,.8F,.4472F};
    auto irradiance=light?light->solarIrradiance:std::array<float,3>{1,1,1};
    SurfacePush push{matrices.viewProjection,
        {camera_.position[0],camera_.position[1],camera_.position[2],settings_.waterLevelMeters},
        {waves->lengths[0],float(waves->cascades),float(cells),camera_.farPlane*.92F},
        {sun[0],sun[1],sun[2],light?1.F:0.F},{irradiance[0],irradiance[1],irradiance[2],shadow?shadow->spanMeters:0.F}};
    const auto& grid = gridIndices_->value();
    rhi::BufferBarrierDesc uploaded{grid.buffer, 0, grid.size};
    uploaded.dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
    uploaded.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    const auto indices = graph.importBuffer("ocean.grid-indices", uploaded);
    const auto surfaceData=surfaceParameters_[slot]->import(graph,"ocean.surface-parameters",true);
    std::optional<FeatureImageBinding> lens;
    if (medium) {
        lens=classifyLens(graph,context,*waves,push,surfaceData);
        board.publish(water::lensSide,*lens);
    }
    drawBindings_->sampled(slot,11,lens ? *lens : fallback,*clamp_,
                           lens ? sampled : VK_IMAGE_LAYOUT_GENERAL);
    auto& layer = medium ? interfacePass_ : surface_;
    const auto pass = layer->scheduleIndexed(graph, res, context.renderExtent,
        medium ? "ocean.two-sided-interface" : "ocean.projected-grid", drawBindings_->set(slot), push,
        indices, gridIndexCount, visibleCrossing ? &*visibleCrossing : nullptr);
    graph.use(pass,surfaceData,RenderGraphUsage::GraphicsStorage,false);
    if (lens) graph.use(pass,lens->resource,RenderGraphUsage::Sampled,false);
    graph.use(pass,opaque.resource,RenderGraphUsage::GraphicsStorage,false);
    if(reflection)graph.use(pass,reflection->radiance.resource,RenderGraphUsage::Sampled,false);
    if(light)graph.use(pass,light->aerialPerspective.resource,RenderGraphUsage::Sampled,false);
    graph.use(pass,waves->displacement.resource,RenderGraphUsage::VertexSampled,false);
    if (shoreField) graph.use(pass, shoreField->surface.resource, RenderGraphUsage::VertexSampled, false);
    graph.use(pass,waves->normalsFoam.resource,RenderGraphUsage::Sampled,false);
    if(shadow)graph.use(pass,shadow->resource,RenderGraphUsage::Sampled,false);
    if(light){
        graph.use(pass,light->skyView.resource,RenderGraphUsage::Sampled,false);
        graph.use(pass,light->transmittance.resource,RenderGraphUsage::Sampled,false);
    }
}

FeatureImageBinding FftOceanFeature::classifyLens(RenderGraph& graph,const RenderContext& context,
        const OceanWaves& waves,const SurfacePush& push,RenderGraph::ResourceId surfaceData) {
    auto& gpu=*context.rhi;
    const auto slot=context.currentFrame;
    if (!lensKernel_) {
        constexpr auto cs=VK_SHADER_STAGE_COMPUTE_BIT;
        const std::vector<rhi::DescriptorBindingDesc> layout{
            {0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,cs},
            {1,VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1,cs},
            {2,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,cs}};
        lensBindings_=std::make_unique<FeatureBindings>(gpu,layout,context.maxFramesInFlight,
            rhi::PushConstantRangeDesc{cs,sizeof(SurfacePush)});
        for (unsigned i=0;i<context.maxFramesInFlight;++i)
            lensBindings_->buffer(i,2,surfaceParameters_.at(i)->value());
        lensKernel_=std::make_unique<FeatureComputeKernel>(gpu,context.shaderDirectory+"/ocean_lens_side.comp.spv",
                                                           lensBindings_->layout(),1);
    }
    const auto extent=context.renderExtent;
    const VkExtent3D size{(extent.width+7)/8+1,(extent.height+7)/8+1,1};
    if (!lensSide_ || !lensSide_->matches(size)) {
        FeatureTextureBatch batch(gpu);
        batch.add(lensSide_,VK_IMAGE_VIEW_TYPE_2D,size,VK_FORMAT_R16G16B16A16_SFLOAT,1,1,
                  {textureUse::computeWrite,textureUse::fragmentRead|textureUse::computeRead});
        batch.commit();
    }
    const auto result=lensSide_->import(graph,"ocean.lens-side");
    lensBindings_->sampled(slot,0,waves.displacement,*repeat_);
    lensBindings_->storage(slot,1,result);
    const auto pass=graph.addCommandPass("ocean.lens-side",[this,slot,push,size](auto& cmd) {
        lensKernel_->dispatch(cmd,0,lensBindings_->set(slot),push,(size.width+7)/8,(size.height+7)/8);
    });
    graph.use(pass,surfaceData,RenderGraphUsage::Storage,false);
    graph.use(pass,waves.displacement.resource,RenderGraphUsage::ComputeSampled,false);
    graph.use(pass,result.resource,RenderGraphUsage::Storage,true);
    return result;
}

void FftOceanFeature::onFrameSubmitted(std::uint64_t) noexcept {
    if (transport_) transport_->submitted();
    if (!pendingKey_) return;

    submittedKey_ = pendingKey_;
    pendingKey_.reset();
    previousFoam_ = 1 - previousFoam_;
    previousTime_ = seconds_;
    previousSeed_ = settings_.seed;
}

void FftOceanFeature::onFrameAbandoned() noexcept {
    pendingKey_.reset();
    if (transport_) transport_->abandoned();
}

void FftOceanFeature::detach(const RenderContext&) noexcept {
    transport_.reset();
    obstacleNodes_.clear();
    gridIndices_.reset();
    mipKernel_.reset();
    mipBindings_.reset();

    depthKernel_.reset();
    depthBindings_.reset();
    depthSnapshot_.reset();
    nearest_.reset();

    surface_.reset();
    interfacePass_.reset();
    crossing_.reset();
    lensKernel_.reset();
    lensBindings_.reset();
    lensSide_.reset();
    drawBindings_.reset();
    repeat_.reset();
    clamp_.reset();

    fft_.reset();
    computeBindings_.reset();
    foamDetail_ = {};
    foamTextures_.reset();

    pendingKey_.reset();
    submittedKey_.reset();
    previousFoam_ = 0;

    roots_.reset();
    coefficients_.reset();
    otherNormals_.reset();
    surfaceParameters_.clear();
    fallbackVolume_.reset();
    displacement_.reset();
    normals_.reset();
    fallback_.reset();
    frequencies_.reset();
    rows_.reset();
    noise_.clear();
    seeds_.clear();
}
} // namespace azurerender
