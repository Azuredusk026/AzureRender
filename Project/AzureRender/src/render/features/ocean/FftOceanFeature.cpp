#include "render/features/ocean/FftOceanFeature.hpp"
#include "render/features/ocean/GaussianNoise.hpp"
#include "render/features/atmosphere/AtmosphereFeature.hpp"

namespace azurerender {
namespace {
constexpr unsigned maxCascades=4;
constexpr unsigned cells=160;
}
void FftOceanFeature::attach(const RenderContext& context) {
    if (size_<2 || size_>128 || (size_&(size_-1))) throw std::invalid_argument("Ocean FFT requires a power-of-two grid of 2 to 128");
    const auto elements=size_*size_*maxCascades;
    auto& allocator=*context.allocator;
    const auto slots=context.maxFramesInFlight;
    fallback_=std::make_unique<FeatureTexture>(*context.rhi,VK_IMAGE_VIEW_TYPE_2D,VkExtent3D{1,1,1},VK_FORMAT_R16G16B16A16_SFLOAT);
    seeds_.resize(slots);
    for (unsigned i=0;i<slots;++i) noise_.push_back(std::make_unique<FeatureBuffer>(allocator,elements*2*sizeof(float),true));
    frequencies_=std::make_unique<FeatureBuffer>(allocator,elements*8*sizeof(float),false);
    rows_=std::make_unique<FeatureBuffer>(allocator,elements*8*sizeof(float),false);
    displacement_=std::make_unique<FeatureTexture>(*context.rhi,VK_IMAGE_VIEW_TYPE_2D_ARRAY,VkExtent3D{size_,size_,1},VK_FORMAT_R32G32B32A32_SFLOAT,maxCascades);
    normals_=std::make_unique<FeatureTexture>(*context.rhi,VK_IMAGE_VIEW_TYPE_2D_ARRAY,VkExtent3D{size_,size_,1},VK_FORMAT_R16G16B16A16_SFLOAT,maxCascades);
    std::vector<rhi::DescriptorBindingDesc> bindings;
    for(unsigned i=0;i<5;++i)bindings.push_back({i,i<3?VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1,VK_SHADER_STAGE_COMPUTE_BIT});
    computeBindings_=std::make_unique<FeatureBindings>(*context.rhi,std::move(bindings),slots,
        rhi::PushConstantRangeDesc{VK_SHADER_STAGE_COMPUTE_BIT,sizeof(SpectrumPush)});
    for(unsigned i=0;i<slots;++i){
        computeBindings_->buffer(i,0,noise_[i]->value());computeBindings_->buffer(i,1,frequencies_->value());
        computeBindings_->buffer(i,2,rows_->value());computeBindings_->image(i,3,displacement_->view());computeBindings_->image(i,4,normals_->view());
    }
    fft_=std::make_unique<FeatureComputeKernel>(*context.rhi,context.shaderDirectory+"/ocean_fft.comp.spv",computeBindings_->layout(),4);
}
void FftOceanFeature::prepare(const SceneFrameData& frame) {
    settings_={};
    if(frame.sceneSnapshot) for(const auto& node:frame.sceneSnapshot->nodes) {
        if(!node.renderComponents)continue;
        if(const auto* value=node.renderComponents->get<OceanSurfaceComponent>()) {settings_=*value;break;}
    }
    seconds_=static_cast<float>(frame.timeSeconds);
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
    const SpectrumPush push{size_,settings_.cascadeCount,settings_.patchLengthMeters,seconds_,
        {std::cos(azimuth)*settings_.windSpeedMetersPerSecond,std::sin(azimuth)*settings_.windSpeedMetersPerSecond},
        .002F*settings_.waveHeightMeters*settings_.waveHeightMeters,0};
    const auto noise=noise_[slot]->import(graph,"ocean.gaussian",true);
    const auto freq=frequencies_->import(graph,"ocean.frequency"),rows=rows_->import(graph,"ocean.horizontal");
    const auto displacement=displacement_->import(graph,"ocean.displacement"),normals=normals_->import(graph,"ocean.normals-foam");
    const std::array<const char*,4> names{{"ocean.phillips-evolution","ocean.stockham-horizontal","ocean.stockham-vertical","ocean.normals-foam"}};
    const std::array<RenderGraph::ResourceId,5> chain{{noise,freq,rows,displacement.resource,normals.resource}};
    for(unsigned i=0;i<4;++i){
        const auto pass=graph.addCommandPass(names[i],[this,push,i,slot](auto& commands){
            fft_->dispatch(commands,i,computeBindings_->set(slot),push,1,push.n,push.cascades);
        });
        graph.setQueue(pass,RenderGraphQueue::AsyncCompute);
        graph.use(pass,chain[i],RenderGraphUsage::Storage,false);
        graph.use(pass,chain[i+1],RenderGraphUsage::Storage,true);
    }
    board.publish(oceanWaves,OceanWaves{displacement,normals,push.patch,push.cascades});
}
void FftOceanFeature::declareStagePasses(RenderFeatureStage phase,RenderGraph& graph,const SceneGraphResources& res,
                                       const RenderContext& context,RenderGraphBlackboard& board) {
    if(phase==stage()){declarePasses(graph,res,context,board);return;}
    const auto* waves=board.find(oceanWaves);if(!waves)return;
    const auto* light=board.find(atmosphereLighting);
    const auto* shadow=board.find(cloudGroundShadow);
    if(!drawBindings_){
        const auto both=VkShaderStageFlags(VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT);
        const std::vector<rhi::DescriptorBindingDesc> fields{{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_VERTEX_BIT},
            {1,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT},
            {2,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT},
            {3,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT}};
        drawBindings_=std::make_unique<FeatureBindings>(*context.rhi,fields,context.maxFramesInFlight,rhi::PushConstantRangeDesc{both,sizeof(SurfacePush)});
        repeat_=std::make_unique<FeatureSampler>(*context.rhi,VK_FILTER_LINEAR,true);
        clamp_=std::make_unique<FeatureSampler>(*context.rhi,VK_FILTER_LINEAR);
    }
    if(!surface_)surface_=std::make_unique<FeatureColorPass>(context,"ocean_surface.vert","ocean_surface.frag",drawBindings_->layout(),true);
    const unsigned slot=context.currentFrame;
    drawBindings_->image(slot,0,waves->displacement.view,repeat_->get());
    drawBindings_->image(slot,1,waves->normalsFoam.view,repeat_->get());
    // A regular 2D fallback is required by the descriptor type even when sky lighting is disabled.
    drawBindings_->image(slot,2,light?light->skyView.view:fallback_->view(),clamp_->get());
    drawBindings_->image(slot,3,shadow?shadow->view:fallback_->view(),clamp_->get());
    const float aspect=float(context.renderExtent.width)/context.renderExtent.height;
    auto sun=light?light->sunDirection:std::array<float,3>{.4F,.8F,.4472F};
    auto irradiance=light?light->solarIrradiance:std::array<float,3>{1,1,1};
    SurfacePush push{internal::multiply(cameraProjectionMatrix(camera_,aspect),cameraViewMatrix(camera_)),
        {camera_.position[0],camera_.position[1],camera_.position[2],settings_.waterLevelMeters},
        {waves->patchLength,float(waves->cascades),float(cells),camera_.farPlane*.92F},
        {sun[0],sun[1],sun[2],light?1.F:0.F},{irradiance[0],irradiance[1],irradiance[2],shadow?shadow->spanMeters:0.F}};
    const auto pass=surface_->schedule(graph,res,context.renderExtent,"ocean.projected-grid",drawBindings_->set(slot),push,cells*cells*6);
    graph.use(pass,waves->displacement.resource,RenderGraphUsage::VertexStorage,false);
    graph.use(pass,waves->normalsFoam.resource,RenderGraphUsage::FragmentStorage,false);
    if(shadow)graph.use(pass,shadow->resource,RenderGraphUsage::FragmentStorage,false);
    if(light)graph.use(pass,light->skyView.resource,RenderGraphUsage::FragmentStorage,false);
}
void FftOceanFeature::detach(const RenderContext&) noexcept {
    surface_.reset();drawBindings_.reset();repeat_.reset();clamp_.reset();fft_.reset();computeBindings_.reset();
    displacement_.reset();normals_.reset();fallback_.reset();frequencies_.reset();rows_.reset();noise_.clear();seeds_.clear();
}
} // namespace azurerender
