#include "scene/RenderComponentSet.hpp"
#include "scene/ShorelineComponent.hpp"
#include "render/features/ocean/FftOceanFeature.hpp"
#include "render/features/ocean/GaussianNoise.hpp"
#include "render/features/ocean/FoamTexture.hpp"
#include <cstring>
#include <cmath>
#include "render/features/atmosphere/AtmosphereFeature.hpp"

namespace azurerender {
namespace {
constexpr unsigned maxCascades=4;
constexpr unsigned cells=320;
// Relative motion over the displaced material chart, in metres per second.
float foamDrift(float windSpeed) {
    return std::clamp(.028F*windSpeed,0.F,.60F);
}
}
void FftOceanFeature::attach(const RenderContext& context) {
    if (size_<2 || size_>256 || (size_&(size_-1))) throw std::invalid_argument("Ocean FFT requires a power-of-two grid of 2 to 256");
    const auto elements=size_*size_*maxCascades;
    auto& allocator=*context.allocator;
    const auto slots=context.maxFramesInFlight;
    fallback_=std::make_unique<FeatureTexture>(*context.rhi,VK_IMAGE_VIEW_TYPE_2D,VkExtent3D{1,1,1},VK_FORMAT_R16G16B16A16_SFLOAT);
    seeds_.resize(slots);
    for(unsigned i=0;i<slots;++i)surfaceParameters_.push_back(std::make_unique<FeatureBuffer>(allocator,sizeof(SurfaceParameters),true));
    for (unsigned i=0;i<slots;++i) noise_.push_back(std::make_unique<FeatureBuffer>(allocator,elements*2*sizeof(float),true));
    coefficients_=std::make_unique<FeatureBuffer>(allocator,elements*4*sizeof(float),false);
    roots_=std::make_unique<FeatureBuffer>(allocator,size_*sizeof(float),false);
    for(auto* target:{&frequencies_,&rows_})
        *target=std::make_unique<FeatureTexture>(*context.rhi,VK_IMAGE_VIEW_TYPE_2D_ARRAY,VkExtent3D{size_,size_,1},VK_FORMAT_R32G32_SFLOAT,4*maxCascades);
    unsigned levels=1;
    while(levels<6 && (1u<<levels)<=size_) ++levels;
    for(auto* target:{&normals_,&otherNormals_})
        *target=std::make_unique<FeatureTexture>(*context.rhi,VK_IMAGE_VIEW_TYPE_2D_ARRAY,VkExtent3D{size_,size_,1},
            VK_FORMAT_R16G16B16A16_SFLOAT,maxCascades,levels);
    displacement_=std::make_unique<FeatureTexture>(*context.rhi,VK_IMAGE_VIEW_TYPE_2D_ARRAY,VkExtent3D{size_,size_,1},VK_FORMAT_R32G32B32A32_SFLOAT,maxCascades);
    if(levels>1){
        const std::vector<rhi::DescriptorBindingDesc> mipFields{
            {0,VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1,VK_SHADER_STAGE_COMPUTE_BIT},
            {1,VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1,VK_SHADER_STAGE_COMPUTE_BIT}};
        mipBindings_=std::make_unique<FeatureBindings>(*context.rhi,mipFields,2*(levels-1),rhi::PushConstantRangeDesc{});
        unsigned set=0;
        for(auto* target:{otherNormals_.get(),normals_.get()}){
            for(unsigned level=1;level<levels;++level,++set){
                mipBindings_->image(set,0,target->mipView(level-1));
                mipBindings_->image(set,1,target->mipView(level));
            }
        }
        mipKernel_=std::make_unique<FeatureComputeKernel>(*context.rhi,context.shaderDirectory+"/ocean_normal_mip.comp.spv",mipBindings_->layout(),1);
    }
    std::vector<rhi::DescriptorBindingDesc> bindings;
    for(unsigned i=0;i<8;++i)bindings.push_back({i,i<3?VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1,VK_SHADER_STAGE_COMPUTE_BIT});
    computeBindings_=std::make_unique<FeatureBindings>(*context.rhi,std::move(bindings),slots,
        rhi::PushConstantRangeDesc{VK_SHADER_STAGE_COMPUTE_BIT,sizeof(SpectrumPush)});
    for(unsigned i=0;i<slots;++i){
        computeBindings_->buffer(i,0,noise_[i]->value());computeBindings_->buffer(i,1,coefficients_->value());
        computeBindings_->buffer(i,2,roots_->value());
        computeBindings_->image(i,3,frequencies_->view());computeBindings_->image(i,4,rows_->view());
        computeBindings_->image(i,5,displacement_->view());
    }
    fft_=std::make_unique<FeatureComputeKernel>(*context.rhi,context.shaderDirectory+"/ocean_fft.comp.spv",computeBindings_->layout(),6);
}
void FftOceanFeature::prepare(const SceneFrameData& frame) {
    settings_={};
    shore_={};
    bed_={};
    if(frame.sceneSnapshot) for(const auto& node:frame.sceneSnapshot->nodes) {
        if(!node.renderComponents)continue;
        if(const auto* value=node.renderComponents->get<OceanSurfaceComponent>()) {
            settings_=*value;
            if(const auto* bed=node.renderComponents->get<ShorelineComponent>();bed && bed->enabled){
                shore_={bed->depthMeters,bed->foamStrength,bed->bottomVisibility,bed->swashPeriodSeconds};
                const float angle=bed->landwardDegrees*.01745329252F;
                bed_={std::cos(angle),std::sin(angle),bed->shorelineOffsetMeters,bed->beachGrade};
                auto packBend=[](const std::array<float,3>& bend,float extra){
                    const float waveNumber=6.283185307F/std::max(.5F,std::abs(bend[1]));
                    return std::array<float,4>{bend[0],waveNumber,bend[2],extra};
                };
                firstBend_=packBend(bed->primaryBend,bed->runupMeters);
                secondBend_=packBend(bed->secondaryBend,0.F);
            }
            break;
        }
    }
    seconds_=static_cast<float>(frame.simulationPresentationSeconds.value_or(frame.timeSeconds));
    camera_=frame.camera.view;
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
    // The inverse FFT uses positive spatial phase. On a sloping shore the
    // spectrum must share k.x - omega*t with Gerstner and incoming swash.
    // Retention and material advection still use forward elapsed time.
    const bool shoaling=bed_[3]>0.F;
    const float spectralTime=shoaling ? -seconds_ : seconds_;
    SpectrumPush push{size_,settings_.cascadeCount,settings_.patchLengthMeters,spectralTime,
        {settings_.windSpeedMetersPerSecond,azimuth,settings_.fetchMeters,settings_.peakEnhancement},
        {settings_.waterDepthMeters,settings_.secondarySwellWeight,settings_.secondaryDirectionDegrees*.01745329252F,settings_.shortWaveFadeMeters},
        {settings_.foamCoverage,settings_.foamThreshold,0,settings_.choppiness},lengths,{}};
    // A refracted wave train has less directional spread at a beach.
    // Keep the two configured swell bearings and their independent weights.
    push.transport[3]=shoaling ? 12.F : 0.F;
    SpectrumKey key{push.patch,float(push.cascades),push.wind[0],push.wind[1],push.wind[2],push.wind[3],
                    push.sea[0],push.sea[1],push.sea[2],push.sea[3],push.transport[3]};
    const bool changed=!submittedKey_||*submittedKey_!=key||previousSeed_!=settings_.seed;
    const float dt=seconds_-previousTime_;
    if(!changed && dt>=0.F && dt<=1.F){
        push.hybrid[2]=std::exp(-dt/settings_.foamPersistence);
        const float distance=dt*foamDrift(settings_.windSpeedMetersPerSecond);
        push.transport={distance*std::cos(azimuth),distance*std::sin(azimuth),dt,push.transport[3]};
    }
    auto& current=previousFoam_?normals_:otherNormals_;auto& prior=previousFoam_?otherNormals_:normals_;
    computeBindings_->image(slot,6,current->mipView(0));computeBindings_->image(slot,7,prior->mipView(0));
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
}
void FftOceanFeature::declareStagePasses(RenderFeatureStage phase,RenderGraph& graph,const SceneGraphResources& res,
                                       const RenderContext& context,RenderGraphBlackboard& board) {
    if(phase==stage()){declarePasses(graph,res,context,board);return;}
    const auto* waves=board.find(oceanWaves);if(!waves)return;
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
            {9,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT}};
        SampledTextureUpload upload;
        upload.width=upload.height=ocean::foamResolution;
        upload.sampler.addressU=upload.sampler.addressV=VK_SAMPLER_ADDRESS_MODE_REPEAT;
        upload.sampler.maxAnisotropy=4.F;
        foamTextures_=std::make_unique<SampledTextureCache>(*context.allocator,*context.rhi);
        foamDetail_=foamTextures_->acquire(ocean::makeFoamTexture(),upload);
        foamTextures_->seal();
        drawBindings_=std::make_unique<FeatureBindings>(*context.rhi,fields,context.maxFramesInFlight,rhi::PushConstantRangeDesc{both,sizeof(SurfacePush)});
        repeat_=std::make_unique<FeatureSampler>(*context.rhi,VK_FILTER_LINEAR,true,true,8.F);
        clamp_=std::make_unique<FeatureSampler>(*context.rhi,VK_FILTER_LINEAR);
    }
    if(!depthBindings_){
        const std::vector<rhi::DescriptorBindingDesc> bindings{
            {0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_COMPUTE_BIT},
            {1,VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1,VK_SHADER_STAGE_COMPUTE_BIT},
            {2,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_COMPUTE_BIT}};
        depthBindings_=std::make_unique<FeatureBindings>(*context.rhi,bindings,context.maxFramesInFlight,
            rhi::PushConstantRangeDesc{VK_SHADER_STAGE_COMPUTE_BIT,sizeof(unsigned)});
        nearest_=std::make_unique<FeatureSampler>(*context.rhi,VK_FILTER_NEAREST);
        depthKernel_=std::make_unique<FeatureComputeKernel>(*context.rhi,context.shaderDirectory+"/ocean_depth.comp.spv",depthBindings_->layout(),1);
    }
    const VkExtent3D extent{context.renderExtent.width,context.renderExtent.height,1};
    if(!depthSnapshot_)depthSnapshot_=std::make_unique<FeatureTexture>(*context.rhi,VK_IMAGE_VIEW_TYPE_2D,extent,VK_FORMAT_R32G32_SFLOAT);
    if(!fallbackVolume_)fallbackVolume_=std::make_unique<FeatureTexture>(*context.rhi,VK_IMAGE_VIEW_TYPE_3D,VkExtent3D{1,1,1},VK_FORMAT_R16G16B16A16_SFLOAT);
    if(!surface_)surface_=std::make_unique<FeatureColorPass>(context,"ocean_surface.vert","ocean_surface.frag",drawBindings_->layout(),true);
    const unsigned slot=context.currentFrame;
    const auto opaque=depthSnapshot_->import(graph,"ocean.opaque-depth");
    depthBindings_->image(slot,0,graph.imageView(res.depth),nearest_->get(),VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    depthBindings_->image(slot,1,opaque.view);
    depthBindings_->image(slot,2,graph.imageView(res.color),nearest_->get(),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    auto copy=graph.addCommandPass("ocean.depth-snapshot",[this,extent,slot](auto& cmd){
        depthKernel_->dispatch(cmd,0,depthBindings_->set(slot),0u,(extent.width+7)/8,(extent.height+7)/8);
    });
    graph.use(copy,res.depth,RenderGraphUsage::ComputeSampled,false);
    graph.use(copy,res.color,RenderGraphUsage::ComputeSampled,false);
    graph.use(copy,opaque.resource,RenderGraphUsage::Storage,true);
    drawBindings_->image(slot,6,opaque.view);
    drawBindings_->image(slot,9,foamDetail_.view,foamDetail_.sampler,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    drawBindings_->image(slot,7,reflection?reflection->radiance.view:fallback_->view(),clamp_->get(),
        reflection?VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:VK_IMAGE_LAYOUT_GENERAL);
    drawBindings_->image(slot,8,light?light->transmittance.view:fallback_->view(),nearest_->get(),
        light?VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:VK_IMAGE_LAYOUT_GENERAL);
    drawBindings_->image(slot,0,waves->displacement.view,repeat_->get(),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    drawBindings_->image(slot,1,waves->normalsFoam.view,repeat_->get(),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    // A regular 2D fallback is required by the descriptor type even when sky lighting is disabled.
    drawBindings_->image(slot,2,light?light->skyView.view:fallback_->view(),clamp_->get(),light?VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:VK_IMAGE_LAYOUT_GENERAL);
    drawBindings_->image(slot,3,shadow?shadow->view:fallback_->view(),clamp_->get(),shadow?VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:VK_IMAGE_LAYOUT_GENERAL);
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
        light?light->planetRadiusAndHeight:std::array<float,2>{},{},shore_,bed_,firstBend_,secondBend_};
    const auto& buffer=surfaceParameters_.at(slot)->value();
    std::memcpy(buffer.mapped,&parameters,sizeof(parameters));context.allocator->flush(buffer,0,sizeof(parameters));
    drawBindings_->buffer(slot,4,buffer);
    drawBindings_->image(slot,5,light?light->aerialPerspective.view:fallbackVolume_->view(),clamp_->get(),light?VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:VK_IMAGE_LAYOUT_GENERAL);
    auto sun=light?light->sunDirection:std::array<float,3>{.4F,.8F,.4472F};
    auto irradiance=light?light->solarIrradiance:std::array<float,3>{1,1,1};
    SurfacePush push{matrices.viewProjection,
        {camera_.position[0],camera_.position[1],camera_.position[2],settings_.waterLevelMeters},
        {waves->lengths[0],float(waves->cascades),float(cells),camera_.farPlane*.92F},
        {sun[0],sun[1],sun[2],light?1.F:0.F},{irradiance[0],irradiance[1],irradiance[2],shadow?shadow->spanMeters:0.F}};
    const auto pass=surface_->schedule(graph,res,context.renderExtent,"ocean.projected-grid",drawBindings_->set(slot),push,cells*cells*6);
    graph.use(pass,surfaceParameters_[slot]->import(graph,"ocean.surface-parameters",true),RenderGraphUsage::GraphicsStorage,false);
    graph.use(pass,opaque.resource,RenderGraphUsage::GraphicsStorage,false);
    if(reflection)graph.use(pass,reflection->radiance.resource,RenderGraphUsage::Sampled,false);
    if(light)graph.use(pass,light->aerialPerspective.resource,RenderGraphUsage::Sampled,false);
    graph.use(pass,waves->displacement.resource,RenderGraphUsage::VertexSampled,false);
    graph.use(pass,waves->normalsFoam.resource,RenderGraphUsage::Sampled,false);
    if(shadow)graph.use(pass,shadow->resource,RenderGraphUsage::Sampled,false);
    if(light){
        graph.use(pass,light->skyView.resource,RenderGraphUsage::Sampled,false);
        graph.use(pass,light->transmittance.resource,RenderGraphUsage::Sampled,false);
    }
}
void FftOceanFeature::onFrameSubmitted(std::uint64_t) noexcept {
    if(!pendingKey_)return;
    submittedKey_=pendingKey_;pendingKey_.reset();previousFoam_=1-previousFoam_;
    previousTime_=seconds_;previousSeed_=settings_.seed;
}
void FftOceanFeature::detach(const RenderContext&) noexcept {
    mipKernel_.reset();mipBindings_.reset();
    depthKernel_.reset();depthBindings_.reset();depthSnapshot_.reset();nearest_.reset();
    surface_.reset();drawBindings_.reset();repeat_.reset();clamp_.reset();fft_.reset();computeBindings_.reset();
    foamDetail_={};foamTextures_.reset();
    pendingKey_.reset();submittedKey_.reset();previousFoam_=0;
    roots_.reset();coefficients_.reset();otherNormals_.reset();
    surfaceParameters_.clear();fallbackVolume_.reset();
    displacement_.reset();normals_.reset();fallback_.reset();frequencies_.reset();rows_.reset();noise_.clear();seeds_.clear();
}
} // namespace azurerender
