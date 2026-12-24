#include "render/features/water/VolumeScatter.hpp"
#include "render/RenderContext.hpp"
#include "render/features/water/BlueNoise.hpp"
#include "render/features/EnvironmentLighting.hpp"
#include "render/features/VolumeLighting.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include <cstring>

namespace azurerender::water {
namespace {
using Vec4=std::array<float,4>;
struct LightBlock {
    Vec4 direction, irradiance, planet, forward, splits;
    std::array<internal::Matrix4,4> cascades;
    Vec4 positionRadius, axis, energy, cone;
    std::array<Vec4,3> box;
    Vec4 boxParameters;
    internal::Matrix4 worldToUnit;
    Vec4 tile, filters;
};
static_assert(sizeof(LightBlock)==35*16);

template<class T>
void upload(const RenderContext& context,const FeatureBuffer& buffer,const T& src) {
    auto& target=buffer.value();
    std::memcpy(target.mapped,&src,sizeof(T));
    context.allocator->flush(target,0,sizeof(T));
}
Vec4 pack(const internal::Vector3& v,float w) { return {v[0],v[1],v[2],w}; }
} // namespace

void VolumeScatter::initialize(const RenderContext& context) {
    if (kernel_) return;
    auto& gpu=*context.rhi;
    constexpr auto cs=VK_SHADER_STAGE_COMPUTE_BIT;
    constexpr auto storage=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    constexpr auto sampled=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    const std::vector<rhi::DescriptorBindingDesc> layout{
        {0,storage,1,cs},{1,sampled,1,cs},{2,storage,1,cs},{3,storage,1,cs},
        {4,sampled,1,cs},{5,sampled,1,cs},{6,sampled,1,cs},{7,sampled,1,cs},
        {8,VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1,cs}};
    point_=std::make_unique<FeatureSampler>(gpu,VK_FILTER_NEAREST);
    linear_=std::make_unique<FeatureSampler>(gpu,VK_FILTER_LINEAR);
    const auto& ranks=blueNoise();
    noise_=std::make_unique<FeatureBuffer>(*context.allocator,sizeof(ranks),true);
    upload(context,*noise_,ranks);
    const unsigned count=context.maxFramesInFlight;
    bindings_=std::make_unique<FeatureBindings>(gpu,layout,count,rhi::PushConstantRangeDesc{});
    frames_.resize(count);
    for (unsigned i=0;i<count;++i) {
        frames_[i]=std::make_unique<FeatureBuffer>(*context.allocator,sizeof(LightBlock),true);
        bindings_->buffer(i,2,frames_[i]->value());
        bindings_->buffer(i,3,noise_->value());
    }
    kernel_=std::make_unique<FeatureComputeKernel>(gpu,context.shaderDirectory+"/water_scatter.comp.spv",
                                                  bindings_->layout(),1);
}

std::optional<FeatureImageBinding> VolumeScatter::schedule(
    RenderGraph& graph,const RenderContext& context,const RenderGraphBlackboard& board,
    const CameraViewDescriptor& camera,const WaterMediumComponent& settings,const FeatureBuffer& parameters,
    RenderGraph::ResourceId buffer,const FeatureImageBinding& endpoints) {
    if (settings.diagnostic>0 && settings.diagnostic<5) return {};
    const auto* lights=board.find(volumeLighting);
    const auto* atmosphere=board.find(atmosphereLighting);
    const auto* cloud=board.find(cloudGroundShadow);
    const auto* sun=board.find(environmentSun);
    const auto* cascade=lights && lights->sun && settings.volumeShadows ? &*lights->sun : nullptr;
    const auto* spot=lights && lights->spot && settings.spotScatter>0 ? &*lights->spot : nullptr;
    const bool missing=spot && settings.volumeShadows && !spot->atlas;
    if (missing && !missingShadow_)
        RuntimeDiagnostics::instance().print("render","Volumetric spot disabled: active light has no shadow page");
    missingShadow_=missing;
    if (missing) spot=nullptr;
    if (settings.sunScatter<=0 || (sun && sun->direction[1]<=0.F)) sun=nullptr;
    if (!sun && !spot) return {};
    if (!sun) {
        cascade=nullptr;
        atmosphere=nullptr;
        cloud=nullptr;
    }
    LightBlock data{};
    const auto forward=internal::normalize(internal::subtract(camera.target,camera.position));
    const unsigned scale=settings.fullResolution ? 1 : 2;
    data.forward=pack(forward,float(scale));
    data.filters={settings.sunAnisotropy,settings.spotAnisotropy,float(settings.lightSteps),0};
    if (sun) {
        const auto dir=internal::normalize(sun->direction);
        data.direction=pack(dir,settings.sunScatter);
        data.irradiance=pack(sun->irradiance,cloud ? cloud->spanMeters : 0.F);
        if (atmosphere) {
            data.planet[0]=atmosphere->planetRadiusAndHeight[0];
            data.planet[1]=atmosphere->planetRadiusAndHeight[1];
        }
        if (cascade && internal::dot(dir,internal::normalize(cascade->direction))<.9999F) cascade=nullptr;
        if (cascade) {
            data.cascades=cascade->projections;
            data.splits=cascade->splits;
        }
    }
    const auto* tile=spot && spot->atlas && settings.volumeShadows ? &*spot->atlas : nullptr;
    if (spot) {
        data.positionRadius=spot->positionRadius;
        data.axis=spot->directionOuter;
        data.energy=spot->colorIntensity;
        data.energy[3]*=settings.spotScatter;
        data.cone=spot->cone;
        data.box=spot->box;
        data.boxParameters=spot->boxParameters;
        if (tile) {
            data.worldToUnit=spot->worldToUnit;
            data.tile=spot->tile;
            data.filters[3]=spot->bias;
        }
    }
    initialize(context);
    const auto slot=context.currentFrame;
    const auto extent=context.renderExtent;
    VkExtent3D size{(extent.width+scale-1)/scale,(extent.height+scale-1)/scale,1};
    auto& result=settings.fullResolution ? full_ : half_;
    if (!result || !result->matches(size)) {
        FeatureTextureBatch batch(*context.rhi);
        batch.add(result,VK_IMAGE_VIEW_TYPE_2D,size,VK_FORMAT_R16G16B16A16_SFLOAT,1,1,
                  {textureUse::computeWrite,textureUse::fragmentRead});
        batch.commit();
    }
    const auto output=result->import(graph,"water.inscatter");
    const auto& frame=*frames_.at(slot);
    upload(context,frame,data);
    const auto lighting=frame.import(graph,"water.lights",true);
    const auto ranks=noise_->import(graph,"water.noise",true);
    bindings_->buffer(slot,0,parameters.value());
    bindings_->sampled(slot,1,endpoints,*point_);
    const auto depth=[&](unsigned index,const FeatureImageBinding* binding) {
        if (binding) bindings_->sampled(slot,index,*binding,*point_,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
        else bindings_->sampled(slot,index,endpoints,*point_);
    };
    depth(4,tile);
    depth(5,cascade ? &cascade->atlas : nullptr);
    bindings_->sampled(slot,6,cloud ? static_cast<const FeatureImageBinding&>(*cloud) : endpoints,*linear_);
    bindings_->sampled(slot,7,atmosphere ? atmosphere->transmittance : endpoints,*point_);
    bindings_->storage(slot,8,output);
    const auto pass=graph.addCommandPass("water.single-scatter",[this,size,slot](auto& cmd) {
        kernel_->dispatchNoPush(cmd,0,bindings_->set(slot),(size.width+7)/8,(size.height+7)/8);
    });
    for (auto id:{buffer,lighting,ranks}) graph.use(pass,id,RenderGraphUsage::Storage,false);
    auto read=[&](const FeatureImageBinding& image) {
        graph.use(pass,image.resource,RenderGraphUsage::ComputeSampled,false);
    };
    read(endpoints);
    if (tile) read(*tile);
    if (cascade) read(cascade->atlas);
    if (cloud) read(*cloud);
    if (atmosphere) read(atmosphere->transmittance);
    graph.use(pass,output.resource,RenderGraphUsage::Storage,true);
    return output;
}
void VolumeScatter::resize() noexcept {
    if (bindings_) bindings_->invalidateTargets();
}
} // namespace azurerender::water
