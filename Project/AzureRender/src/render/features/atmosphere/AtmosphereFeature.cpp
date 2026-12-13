#include "scene/RenderComponentSet.hpp"
#include "render/features/atmosphere/AtmosphereFeature.hpp"
#include "render/features/atmosphere/SolarImage.hpp"
#include "extensions/ISceneRenderer.hpp"

namespace azurerender {
namespace {
constexpr std::array<VkExtent3D, 4> sizes{{{128,32,1}, {24,24,1}, {160,64,1}, {32,16,16}}};
constexpr std::array<const char*,4> names{{"atmosphere.transmittance","atmosphere.multiple-scattering",
                                           "atmosphere.sky-view","atmosphere.aerial-perspective"}};
std::array<float,4> pack(const std::array<float,3>& value,float w) { return {value[0],value[1],value[2],w}; }
}
void AtmosphereFeature::attach(const RenderContext& context) {
    settings_.enabled = true;
    std::vector<rhi::DescriptorBindingDesc> bindings;
    for (unsigned i = 0; i < sizes.size(); ++i) {
        bindings.push_back({i,VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1,VK_SHADER_STAGE_COMPUTE_BIT});
        tables_[i] = std::make_unique<FeatureTexture>(*context.rhi, i == 3 ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D,
            sizes[i], i == 0 ? VK_FORMAT_R32G32B32A32_SFLOAT : VK_FORMAT_R16G16B16A16_SFLOAT);
    }
    bindings_ = std::make_unique<FeatureBindings>(*context.rhi, std::move(bindings), 1,
        rhi::PushConstantRangeDesc{VK_SHADER_STAGE_COMPUTE_BIT,sizeof(Push)});
    for (unsigned i = 0; i < tables_.size(); ++i) bindings_->image(0,i,tables_[i]->view());
    kernel_ = std::make_unique<FeatureComputeKernel>(*context.rhi,context.shaderDirectory+"/atmosphere_luts.comp.spv",
                                                     bindings_->layout(),4);
}
void AtmosphereFeature::prepare(const SceneFrameData& frame) {
    settings_ = {};
    settings_.enabled = true;
    if (frame.sceneSnapshot) {
        for (const auto& node : frame.sceneSnapshot->nodes) {
            if (!node.renderComponents) continue;
            if (const auto* value = node.renderComponents->get<AtmosphereComponent>()) { settings_ = *value; break; }
        }
    }
    camera_ = frame.camera.view;
    observerAltitude_ = std::max(0.F, camera_.position[1]);
}
void AtmosphereFeature::declarePasses(RenderGraph& graph,const SceneGraphResources&,const RenderContext&,
                                      RenderGraphBlackboard& board) {
    if (!settings_.enabled) return;
    const auto& s = settings_;
    Push p{{s.planetRadiusMeters,s.atmosphereHeightMeters,s.rayleighScaleHeightMeters,s.mieScaleHeightMeters},
        pack(s.rayleighScatteringPerMeter,s.mieScatteringPerMeter),pack(s.ozoneAbsorptionPerMeter,s.mieAbsorptionPerMeter),
        pack(s.sunDirection,s.mieAnisotropy),pack(s.solarIrradiance,observerAltitude_),pack(s.groundAlbedo,s.ozoneCenterMeters),
        {s.ozoneHalfWidthMeters,s.rayleighMaximumAltitudeMeters,s.mieMaximumAltitudeMeters,s.sunDiskRadiusDegrees*.01745329252F}};
    const OpticalKey key{{p.sphere,p.rayleighMie,p.ozoneMie,p.ground,p.profile,{s.mieAnisotropy,0,0,0}}};
    const bool changed = !submitted_ || *submitted_ != key;
    std::array<FeatureImageBinding,4> images;
    for (unsigned i = 0; i < images.size(); ++i) images[i] = tables_[i]->import(graph,names[i]);
    for (unsigned i = changed ? 0 : 2; i < images.size(); ++i) {
        auto pass = graph.addCommandPass(names[i], [this,p,i](auto& commands) {
            kernel_->dispatch(commands,i,bindings_->set(0),p,(sizes[i].width+7)/8,(sizes[i].height+7)/8,sizes[i].depth);
        });
        graph.setQueue(pass,RenderGraphQueue::AsyncCompute);
        if (i >= 1) graph.use(pass,images[0].resource,RenderGraphUsage::Storage,false);
        if (i >= 2) graph.use(pass,images[1].resource,RenderGraphUsage::Storage,false);
        graph.use(pass,images[i].resource,RenderGraphUsage::Storage,true);
    }
    if (changed) pending_ = key;
    board.publish(atmosphereLighting,AtmosphereLighting{images[0],images[1],images[2],images[3],s.sunDirection,s.solarIrradiance,
        {s.fogBaseMeters,s.fogTopMeters,s.fogMeanFreePathMeters,s.fogAnisotropy},s.fogTint,
        {s.planetRadiusMeters,s.atmosphereHeightMeters},changed});
}
void AtmosphereFeature::declareStagePasses(RenderFeatureStage phase, RenderGraph& graph, const SceneGraphResources& res,
                                         const RenderContext& context, RenderGraphBlackboard& board) {
    if (phase == RenderFeatureStage::ComputePrepass) {
        if (settings_.enabled) board.publish(environmentSun,EnvironmentSun{settings_.sunDirection,settings_.solarIrradiance});
        return;
    }
    if (phase == stage()) { declarePasses(graph,res,context,board); return; }
    const auto* light = board.find(atmosphereLighting);
    if (!light) return;
    if (!drawBindings_) {
        std::vector<rhi::DescriptorBindingDesc> fields;
        for(unsigned i=0;i<5;++i) fields.push_back({i,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT});
        drawBindings_ = std::make_unique<FeatureBindings>(*context.rhi,std::move(fields),2*context.maxFramesInFlight,
            rhi::PushConstantRangeDesc{VK_SHADER_STAGE_FRAGMENT_BIT,sizeof(ViewPush)});
        linear_ = std::make_unique<FeatureSampler>(*context.rhi,VK_FILTER_LINEAR);
        nearest_ = std::make_unique<FeatureSampler>(*context.rhi,VK_FILTER_NEAREST);
    }
    if (!composite_) composite_ = std::make_unique<FeatureColorPass>(context,"blackhole.vert","atmosphere_composite.frag",
                                                                     drawBindings_->layout(),false);
    const bool diffraction=phase==RenderFeatureStage::Transparent;
    const unsigned slot=context.currentFrame+(diffraction?context.maxFramesInFlight:0);
    const float aspect=float(context.renderExtent.width)/context.renderExtent.height;
    const auto& view=featureViewMatrices(board,camera_,aspect);
    constexpr float radiansPerDegree = .01745329252F;
    const float radius=settings_.sunDiskRadiusDegrees*radiansPerDegree;
    const auto image=atmosphere::projectSolarImage(view.viewProjection,settings_.sunDirection,radius,
        float(context.renderExtent.width),float(context.renderExtent.height));
    if(diffraction && image.edgeWeight<=0.F)return;
    const auto* clouds=diffraction?board.find(cloudReflection):nullptr;
    drawBindings_->image(slot,0,light->skyView.view,linear_->get(),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    drawBindings_->image(slot,1,light->aerialPerspective.view,linear_->get(),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    drawBindings_->image(slot,2,graph.imageView(res.depth),nearest_->get(),VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    ViewPush push{view.inverseViewProjection,
                  pack(camera_.position,settings_.sunDiskRadiusDegrees*radiansPerDegree),
                  pack(settings_.sunDirection,settings_.mieAnisotropy),pack(settings_.solarIrradiance,settings_.mieScatteringPerMeter*settings_.mieScaleHeightMeters),
                  {settings_.planetRadiusMeters,settings_.atmosphereHeightMeters,observerAltitude_,0.F}};
    drawBindings_->image(slot,3,light->transmittance.view,nearest_->get(),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    drawBindings_->image(slot,4,clouds?clouds->radiance.view:light->skyView.view,linear_->get(),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    if(diffraction){
        push.observer={image.u,image.v,image.radiusPixels,image.edgeWeight};
        push.sun[3]=clouds?1.F:0.F;
        push.solar[3]=radius;
        push.shell[3]=1.F;
    }
    const auto draw = composite_->schedule(graph,res,context.renderExtent,
        diffraction?"atmosphere.solar-diffraction":"atmosphere.composite",drawBindings_->set(slot),push);
    if(clouds)graph.use(draw,clouds->radiance.resource,RenderGraphUsage::Sampled,false);
    graph.use(draw,light->transmittance.resource,RenderGraphUsage::Sampled,false);
    graph.use(draw,light->skyView.resource,RenderGraphUsage::Sampled,false);
    graph.use(draw,light->aerialPerspective.resource,RenderGraphUsage::Sampled,false);
    graph.use(draw,res.depth,RenderGraphUsage::Sampled,false);
}
void AtmosphereFeature::onFrameSubmitted(std::uint64_t) noexcept {
    if (pending_) submitted_ = pending_;
    pending_.reset();
}
void AtmosphereFeature::detach(const RenderContext&) noexcept {
    composite_.reset();drawBindings_.reset();linear_.reset();nearest_.reset();
    kernel_.reset();
    bindings_.reset();
    for (auto& image : tables_) image.reset();
    pending_.reset();
    submitted_.reset();
}
} // namespace azurerender
