#include "render/features/EnvironmentSelection.hpp"
#include "render/features/volumetric_clouds/VolumetricCloudsFeature.hpp"
#include <cstring>
#include <limits>
#include <stdexcept>

namespace azurerender {
namespace {
using Type=VkDescriptorType;
constexpr Type storageImage=VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,sampled=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
               buffer=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
auto makeBindings(const RenderContext& context,std::initializer_list<Type> types,unsigned slots,VkShaderStageFlags stage,unsigned pushSize){
    std::vector<rhi::DescriptorBindingDesc> desc;
    for(auto type:types)desc.push_back({static_cast<unsigned>(desc.size()),type,1,stage});
    return std::make_unique<FeatureBindings>(*context.rhi,std::move(desc),slots,rhi::PushConstantRangeDesc{stage,pushSize});
}
std::array<float,4> asVector(const std::array<float,3>& v,float w){return {v[0],v[1],v[2],w};}
}
void VolumetricCloudsFeature::attach(const RenderContext& context){
    const auto slots=context.maxFramesInFlight;
    if (!slots || slots > std::numeric_limits<unsigned>::max() / 2)
        throw std::invalid_argument("Invalid cloud frame slot count");
    repeat_=std::make_unique<FeatureSampler>(*context.rhi,VK_FILTER_LINEAR,true);
    linear_=std::make_unique<FeatureSampler>(*context.rhi,VK_FILTER_LINEAR);
    nearest_=std::make_unique<FeatureSampler>(*context.rhi,VK_FILTER_NEAREST);
    noiseSets_=makeBindings(context,{storageImage},3,VK_SHADER_STAGE_COMPUTE_BIT,4);
    shadowSets_=makeBindings(context,{buffer,sampled,sampled,storageImage,sampled},slots,VK_SHADER_STAGE_COMPUTE_BIT,4);
    marchSets_=makeBindings(context,{buffer,sampled,sampled,sampled,sampled,sampled,storageImage,storageImage,sampled,sampled,sampled,sampled,sampled,sampled},2*slots,VK_SHADER_STAGE_COMPUTE_BIT,4);
    temporalSets_=makeBindings(context,{buffer,sampled,sampled,sampled,sampled,storageImage},slots,VK_SHADER_STAGE_COMPUTE_BIT,4);
    compositeSets_=makeBindings(context,{sampled,sampled,sampled},slots,VK_SHADER_STAGE_FRAGMENT_BIT,sizeof(ViewPush));
    receiverSets_=makeBindings(context,{sampled,sampled},slots,VK_SHADER_STAGE_FRAGMENT_BIT,sizeof(ViewPush));
    using namespace textureUse;
    FeatureTextureBatch batch(*context.rhi);
    constexpr auto rgba = VK_FORMAT_R16G16B16A16_SFLOAT;
    for (unsigned i = 0; i < noise_.size(); ++i) {
        const unsigned edge = 128u >> i;
        batch.add(noise_[i], VK_IMAGE_VIEW_TYPE_3D, {edge, edge, edge}, rgba, 1, 1,
                  {computeWrite, computeRead | copySource});
    }
    batch.add(weather_, VK_IMAGE_VIEW_TYPE_2D, {256, 256, 1}, rgba, 1, 1,
              {computeWrite, computeRead | copySource});
    batch.add(shadow_, VK_IMAGE_VIEW_TYPE_2D, {128, 128, 1}, rgba, 1, 1,
              {computeWrite, computeRead | fragmentRead | copySource});
    batch.commit();
    for (unsigned i = 0; i < noise_.size(); ++i)
        noiseSets_->image(i, 0, noise_[i]->view());
    noiseSets_->image(2, 0, weather_->view());
    parameters_.resize(slots);
    for(unsigned i=0;i<slots;++i){
        auto& slot = parameters_[i];
        slot.shadow = std::make_unique<FeatureBuffer>(*context.allocator, sizeof(FrameParameters), true);
        slot.integration = std::make_unique<FeatureBuffer>(*context.allocator, sizeof(FrameParameters), true);
        shadowSets_->buffer(i, 0, slot.shadow->value());
        shadowSets_->image(i,1,noise_[0]->view(),repeat_->get(),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        shadowSets_->image(i,2,noise_[1]->view(),repeat_->get(),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        temporalSets_->buffer(i, 0, slot.integration->value());
        marchSets_->buffer(i, 0, slot.integration->value());
        marchSets_->buffer(i + slots, 0, slot.integration->value());
        shadowSets_->image(i,4,weather_->view(),repeat_->get(),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        shadowSets_->image(i,3,shadow_->view());
        for (unsigned index : {i, i + slots}) {
            marchSets_->sampled(index, 1, noise_[0]->binding(), *repeat_);
            marchSets_->sampled(index, 2, noise_[1]->binding(), *repeat_);
            marchSets_->sampled(index, 9, weather_->binding(), *repeat_);
            marchSets_->sampled(index, 13, shadow_->binding(), *linear_);
        }
    }
    noiseKernel_=std::make_unique<FeatureComputeKernel>(*context.rhi,context.shaderDirectory+"/cloud_noise.comp.spv",noiseSets_->layout(),2);
    weatherKernel_=std::make_unique<FeatureComputeKernel>(*context.rhi,context.shaderDirectory+"/cloud_weather.comp.spv",noiseSets_->layout(),1);
    temporalKernel_=std::make_unique<FeatureComputeKernel>(*context.rhi,context.shaderDirectory+"/cloud_temporal.comp.spv",temporalSets_->layout(),1);
    shadowKernel_=std::make_unique<FeatureComputeKernel>(*context.rhi,context.shaderDirectory+"/cloud_shadow.comp.spv",shadowSets_->layout(),1);
    marchKernel_=std::make_unique<FeatureComputeKernel>(*context.rhi,context.shaderDirectory+"/cloud_march.comp.spv",marchSets_->layout(),2);
}
void VolumetricCloudsFeature::resize(const RenderContext&){
    if (receiverSets_) receiverSets_->invalidateTargets();
    if (marchSets_) marchSets_->invalidateTargets();
    if (compositeSets_) compositeSets_->invalidateTargets();
    receiverPass_.reset();
    compositePass_.reset();
    last_ = 0;
    hasHistory_=pendingHistory_=false;
}
void VolumetricCloudsFeature::prepare(const SceneFrameData& data) {
    selectEnvironmentComponent(data.sceneSnapshot.get(), settings_);
    authoredSun_ = {};
    AtmosphereComponent atmosphere;
    if (settings_.enabled && selectEnvironmentComponent(data.sceneSnapshot.get(), atmosphere)) {
        authoredSun_ = {atmosphere.sunDirection, atmosphere.solarIrradiance};
    }
    time_ = static_cast<float>(data.simulationPresentationSeconds.value_or(data.timeSeconds));
    camera_ = data.camera.view;
    if (!settings_.enabled) hasHistory_ = false;
}
RenderGraph::ResourceId VolumetricCloudsFeature::upload(
    RenderGraph& graph, const RenderContext& context, FeatureBuffer& destination, const char* name) const {
    const auto& mapped = destination.value();
    std::memcpy(mapped.mapped, &frame_, sizeof(frame_));
    context.allocator->flush(mapped, 0, sizeof(frame_));
    return destination.import(graph, name, true);
}
void VolumetricCloudsFeature::declarePasses(RenderGraph& graph,const SceneGraphResources&,const RenderContext& context,RenderGraphBlackboard& board){
    if (!settings_.enabled || !context.renderExtent.width || !context.renderExtent.height) return;
    const unsigned slot=context.currentFrame;
    if (parameters_.size() != context.maxFramesInFlight || slot >= parameters_.size())
        throw std::invalid_argument("Cloud frame slot does not match the attached view");
    const auto* published=board.find(environmentSun);
    const EnvironmentSun& lighting=published?*published:authoredSun_;
    const float angle=settings_.windDirectionDegrees*.01745329252F;
    const auto& matrices=featureViewMatrices(board,camera_,float(context.renderExtent.width)/context.renderExtent.height);
    frame_.vp=matrices.viewProjection;frame_.inverseVP=matrices.inverseViewProjection;
    frame_.eyeTime=asVector(camera_.position,time_);
    frame_.layer={settings_.baseAltitudeMeters,settings_.layerThicknessMeters,settings_.coverage,settings_.extinctionPerMeter};
    frame_.wind={std::cos(angle)*settings_.windSpeedMetersPerSecond,std::sin(angle)*settings_.windSpeedMetersPerSecond,float(settings_.maxSteps),0};
    frame_.sun=asVector(lighting.direction,0);frame_.irradiance=asVector(lighting.irradiance,0);
    frame_.curvature={settings_.earthCurvature?settings_.planetRadiusMeters:0.F,settings_.altitudeDistortion,settings_.densityMultiplier,float(settings_.lightSteps)};
    frame_.scattering={settings_.powderEffectIntensity,settings_.multiScattering,1.F/settings_.shapeScale,0};
    frame_.tint=asVector(settings_.scatteringTint,0);
    frame_.shadow={settings_.shadowSpanMeters,0,0,0};
    const float dt=time_-previous_.eyeTime[3];
    const auto windShift=internal::translation(-frame_.wind[0]*dt,0.F,-frame_.wind[1]*dt);
    frame_.previousVP=internal::multiply(previous_.vp,windShift);
    float angularDelta=0.F;
    for(unsigned i=0;i<3;++i){
        const float delta=previous_.sun[i]-frame_.sun[i];
        angularDelta+=delta*delta;
    }
    const float retention=std::max(0.F,1.F-std::sqrt(angularDelta)*60.F);
    const bool reuse=hasHistory_&&dt>=0&&dt<1&&previous_.layer==frame_.layer&&retention>0.F
                     &&previous_.curvature==frame_.curvature&&previous_.scattering==frame_.scattering&&previous_.tint==frame_.tint&&previous_.wind==frame_.wind&&previous_.irradiance==frame_.irradiance;
    frame_.temporal={reuse?retention*settings_.historyWeight:0.F,dt,float(serial_%256),0};
    frame_.atmosphereShell = {};
    const auto shadowParameters = upload(graph, context, *parameters_[slot].shadow, "clouds.shadow-frame");
    const auto shadow=shadow_->import(graph,"clouds.ground-shadow");
    const Medium fields{noise_[0]->import(graph,"clouds.shape"),noise_[1]->import(graph,"clouds.detail"),weather_->import(graph,"clouds.weather"),shadow};
    if(!hasNoise_){
        for(unsigned i=0;i<2;++i){
            const auto pass=graph.addCommandPass(i?"clouds.detail-noise":"clouds.shape-noise",[this,i](auto& cmd){
                unsigned groups=32>>i;noiseKernel_->dispatch(cmd,i,noiseSets_->set(i),0u,groups,groups,groups);
            });
            graph.setQueue(pass,RenderGraphQueue::AsyncCompute);
            graph.use(pass,i?fields.detail.resource:fields.shape.resource,RenderGraphUsage::Storage,true);
        }
        const auto weatherPass=graph.addCommandPass("clouds.weather-map",[this](auto& cmd){
            weatherKernel_->dispatch(cmd,0,noiseSets_->set(2),0u,32,32);
        });
        graph.setQueue(weatherPass,RenderGraphQueue::AsyncCompute);
        graph.use(weatherPass,fields.weather.resource,RenderGraphUsage::Storage,true);
        pendingNoise_=true;
    }
    auto pass=graph.addCommandPass("clouds.ground-shadow",[this,slot](auto& cmd){shadowKernel_->dispatch(cmd,0,shadowSets_->set(slot),0u,16,16);});
    graph.setQueue(pass,RenderGraphQueue::AsyncCompute);
    for(auto input:{fields.shape.resource,fields.detail.resource,fields.weather.resource})graph.use(pass,input,RenderGraphUsage::ComputeSampled,false);
    graph.use(pass,shadowParameters,RenderGraphUsage::Storage,false);
    graph.use(pass,shadow.resource,RenderGraphUsage::Storage,true);
    board.publish(cloudNoiseVolumes,CloudNoiseVolumes{fields.shape,fields.detail,fields.weather});
    board.publish(medium,fields);board.publish(cloudGroundShadow,CloudShadowBinding{shadow,settings_.shadowSpanMeters,settings_.baseAltitudeMeters,lighting.direction});
}
void VolumetricCloudsFeature::receiver(RenderGraph& graph,const SceneGraphResources& res,const RenderContext& context,const FeatureImageBinding& shadow){
    const unsigned slot=context.currentFrame;
    if(!receiverPass_)receiverPass_=std::make_unique<FeatureColorPass>(context,"fullscreen_triangle.vert","cloud_receiver.frag",receiverSets_->layout(),false,rhi::PrimaryColorBlend::Multiply);
    receiverSets_->sampled(slot, 0, shadow, *linear_);
    receiverSets_->screen(slot, 1, graph, res.depth, *nearest_, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    auto pass=receiverPass_->schedule(graph,res,context.renderExtent,"clouds.scene-shadow",receiverSets_->set(slot),ViewPush{frame_.inverseVP,asVector(camera_.position,settings_.shadowSpanMeters)});
    graph.use(pass,shadow.resource,RenderGraphUsage::Sampled,false);graph.use(pass,res.depth,RenderGraphUsage::Sampled,false);
}
VolumetricCloudsFeature::Resolved VolumetricCloudsFeature::integrate(RenderGraph& graph,const SceneGraphResources& res,const RenderContext& context,const Medium& fields,const AtmosphereLighting* lighting){
    const unsigned slot=context.currentFrame;
    const auto halfSize = [](unsigned n) { return n / 2 + n % 2; };
    const VkExtent3D half{halfSize(context.renderExtent.width), halfSize(context.renderExtent.height), 1};
    const VkExtent3D quarter{halfSize(half.width), halfSize(half.height), 1};
    if (history_.empty() || !history_.front().color->matches(half)) {
        constexpr auto rgba = VK_FORMAT_R16G16B16A16_SFLOAT;
        constexpr auto distance = VK_FORMAT_R32G32B32A32_SFLOAT;
        using namespace textureUse;
        FeatureTextureBatch batch(*context.rhi);
        batch.add(traceColor_, VK_IMAGE_VIEW_TYPE_2D, quarter, rgba);
        batch.add(traceDepth_, VK_IMAGE_VIEW_TYPE_2D, quarter, distance);
        // Keep one more pair than the in-flight frame count.
        std::vector<History> history(parameters_.size() + 1);
        for (auto& entry : history) {
            batch.add(entry.color, VK_IMAGE_VIEW_TYPE_2D, half, rgba, 1, 1,
                      {computeRead | computeWrite, fragmentRead});
            batch.add(entry.distance, VK_IMAGE_VIEW_TYPE_2D, half, distance, 1, 1,
                      {computeRead | computeWrite, fragmentRead});
        }
        batch.commit();
        history_.swap(history);
        last_ = 0;
        rawColor_.reset();
        frame_.temporal[0] = 0.F;
        hasHistory_ = pendingHistory_ = false;
    }
    const auto traced=traceColor_->import(graph,"clouds.quarter-scattering");
    const auto tracedDepth=traceDepth_->import(graph,"clouds.quarter-distance");
    const auto& next = history_[nextHistory()];
    const auto prior = history_[last_].color->import(graph, "clouds.prior-color");
    const auto priorDepth = history_[last_].distance->import(graph, "clouds.prior-distance");
    const auto current = next.color->import(graph, "clouds.color");
    const auto dist = next.distance->import(graph, "clouds.distance");
    frame_.temporal[3]=lighting?1.F:0.F;
    if (!canReuseAtmosphereLighting(previous_.temporal[3]>.5F,lighting))
        frame_.temporal[0]=0.F;
    frame_.atmosphereShell=lighting?lighting->planetRadiusAndHeight:std::array<float,2>{};
    const bool resolveHistory=frame_.temporal[0]>0.F;
    auto marchColor=current;
    if(resolveHistory){
        if (!rawColor_) {
            FeatureTextureBatch batch(*context.rhi);
            batch.add(rawColor_, VK_IMAGE_VIEW_TYPE_2D, half, VK_FORMAT_R16G16B16A16_SFLOAT);
            batch.commit();
        }
        marchColor=rawColor_->import(graph,"clouds.fresh-radiance");
    }
    auto& integration = *parameters_.at(slot).integration;
    const auto parameters = upload(graph, context, integration, "clouds.frame");
    // Each in-flight frame binds separate trace and reconstruction outputs.
    const unsigned anchorSlot=slot+context.maxFramesInFlight;
    const auto bindMarch=[&](unsigned index,const FeatureImageBinding& out,const FeatureImageBinding& distance,
                             const FeatureImageBinding& guide,const FeatureImageBinding& guideDepth){
        marchSets_->screen(index, 3, graph, res.depth, *nearest_, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
        marchSets_->sampled(index, 4, prior, *nearest_);
        marchSets_->sampled(index, 5, priorDepth, *nearest_);
        marchSets_->storage(index, 6, out);
        marchSets_->storage(index, 7, distance);
        marchSets_->sampled(index, 8, lighting ? lighting->skyView : prior, *linear_);
        marchSets_->sampled(index, 10, lighting ? lighting->transmittance : prior, *nearest_);
        marchSets_->sampled(index, 11, guide, *nearest_);
        marchSets_->sampled(index, 12, guideDepth, *nearest_);
    };
    bindMarch(anchorSlot,traced,tracedDepth,prior,priorDepth);
    bindMarch(slot,marchColor,dist,traced,tracedDepth);
    auto trace=graph.addCommandPass("clouds.quarter-trace",[this,anchorSlot,quarter](auto& cmd){
        marchKernel_->dispatch(cmd,0,marchSets_->set(anchorSlot),0u,(quarter.width+7)/8,(quarter.height+7)/8);
    });
    auto march=graph.addCommandPass("clouds.ray-march",[this,slot,half](auto& cmd){
        marchKernel_->dispatch(cmd,1,marchSets_->set(slot),0u,(half.width+7)/8,(half.height+7)/8);
    });
    for(auto pass:{trace,march}){
        graph.setQueue(pass,RenderGraphQueue::AsyncCompute);
        graph.use(pass,parameters,RenderGraphUsage::Storage,false);
        for(auto input:{fields.shape.resource,fields.detail.resource,fields.weather.resource,fields.shadow.resource,prior.resource,priorDepth.resource,res.depth})
            graph.use(pass,input,RenderGraphUsage::ComputeSampled,false);
        if(lighting){
            graph.use(pass,lighting->skyView.resource,RenderGraphUsage::ComputeSampled,false);
            graph.use(pass,lighting->transmittance.resource,RenderGraphUsage::ComputeSampled,false);
        }
    }
    for(auto img:{traced.resource,tracedDepth.resource}){
        graph.use(trace,img,RenderGraphUsage::Storage,true);
        graph.use(march,img,RenderGraphUsage::ComputeSampled,false);
    }
    graph.use(march,marchColor.resource,RenderGraphUsage::Storage,true);
    graph.use(march,dist.resource,RenderGraphUsage::Storage,true);
    if(resolveHistory){
        temporalSets_->sampled(slot, 1, marchColor, *nearest_);
        temporalSets_->sampled(slot, 2, dist, *nearest_);
        temporalSets_->sampled(slot, 3, prior, *linear_);
        temporalSets_->sampled(slot, 4, priorDepth, *nearest_);
        temporalSets_->storage(slot, 5, current);
        auto resolve=graph.addCommandPass("clouds.temporal-resolve",[this,slot,half](auto& cmd){
            temporalKernel_->dispatch(cmd,0,temporalSets_->set(slot),0u,(half.width+7)/8,(half.height+7)/8);
        });
        graph.setQueue(resolve,RenderGraphQueue::AsyncCompute);
        graph.use(resolve,parameters,RenderGraphUsage::Storage,false);
        for(auto input:{marchColor.resource,dist.resource,prior.resource,priorDepth.resource})
            graph.use(resolve,input,RenderGraphUsage::ComputeSampled,false);
        graph.use(resolve,current.resource,RenderGraphUsage::Storage,true);
    }
    pendingHistory_=true;
    return {current,dist};
}

void VolumetricCloudsFeature::composite(RenderGraph& graph, const SceneGraphResources& res,
                                        const RenderContext& context, const Resolved& layer) {
    const auto& [current, dist] = layer;
    const auto slot = context.currentFrame;
    if (!compositePass_) {
        compositePass_ = std::make_unique<FeatureColorPass>(
            context, "fullscreen_triangle.vert", "cloud_composite.frag", compositeSets_->layout(), false);
    }
    compositeSets_->sampled(slot, 0, current, *nearest_);
    compositeSets_->sampled(slot, 1, dist, *nearest_);
    compositeSets_->screen(slot, 2, graph, res.depth, *nearest_, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);

    auto composite = compositePass_->schedule(
        graph, res, context.renderExtent, "clouds.bilateral-composite",
        compositeSets_->set(slot), ViewPush{frame_.inverseVP, frame_.eyeTime});
    graph.use(composite, current.resource, RenderGraphUsage::Sampled, false);
    graph.use(composite, dist.resource, RenderGraphUsage::Sampled, false);
    graph.use(composite, res.depth, RenderGraphUsage::Sampled, false);
}

void VolumetricCloudsFeature::declareStagePasses(RenderFeatureStage phase, RenderGraph& graph,
                                                 const SceneGraphResources& res, const RenderContext& context,
                                                 RenderGraphBlackboard& board) {
    if (phase == stage()) {
        declarePasses(graph, res, context, board);
        return;
    }

    if (phase == RenderFeatureStage::OpaqueScene) {
        if (auto shadow = board.find(cloudGroundShadow)) {
            receiver(graph, res, context, *shadow);
        }
        if (auto fields = board.find(medium)) {
            const auto* light = board.find(atmosphereLighting);
            const auto* background = board.find(requestCloudBackground);
            frame_.shadow[1] = background && *background ? 1.F : 0.F;
            const auto layer = integrate(graph, res, context, *fields, light);

            // Water samples the cloud lighting before it writes the final depth.
            board.publish(cloudReflection, CloudReflection{layer.current, frame_.vp, light != nullptr});
            if (frame_.temporal[0] > 0.F) {
                board.publish(cloudHistoryProjection, frame_.previousVP);
            }
            board.publish(resolved, layer);
        }
        return;
    }

    if (auto layer = board.find(resolved)) {
        composite(graph, res, context, *layer);
    }
}

void VolumetricCloudsFeature::onFrameSubmitted(std::uint64_t) noexcept {
    if(pendingNoise_)hasNoise_=true;
    if(pendingHistory_){last_=nextHistory();previous_=frame_;hasHistory_=true;++serial_;}
    onFrameAbandoned();
}
void VolumetricCloudsFeature::detach(const RenderContext& context) noexcept {
    resize(context);
    rawColor_.reset();
    traceColor_.reset();
    traceDepth_.reset();
    history_.clear();

    weatherKernel_.reset();
    temporalKernel_.reset();
    noiseKernel_.reset();
    marchKernel_.reset();
    shadowKernel_.reset();

    temporalSets_.reset();
    noiseSets_.reset();
    shadowSets_.reset();
    marchSets_.reset();
    receiverSets_.reset();
    compositeSets_.reset();

    parameters_.clear();
    shadow_.reset();
    weather_.reset();
    for (auto& image : noise_) image.reset();

    linear_.reset();
    nearest_.reset();
    repeat_.reset();
    hasNoise_ = pendingNoise_ = false;
    serial_ = 0;
}
}
