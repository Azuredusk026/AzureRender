#include "SkyPass.hpp"
#include "SkyLayerUniform.hpp"
#include "render/LinearMath.hpp"
#include "render/CameraProjection.hpp"
#include "render/FullscreenTriangle.hpp"
#include <cstring>
namespace azurerender {
using namespace internal;
void SkyPass::load(const RenderContext& c){
 load(c.deviceContext(), c.viewContext(), c.renderSettings ? &c.renderSettings->sky : nullptr);
}
void SkyPass::load(const RenderDeviceContext& device, const RenderViewContext& view, const SkySettings* sky) {
 rhi_ = device.rhi;
 allocator_ = device.allocator;
 if (!rhi_ || !allocator_) throw std::invalid_argument("Sky pass requires host RHI and allocator");
 settings_ = sky ? *sky : SkySettings{};
 resize(view);
 try{
  EnvironmentImage source;if(!view.environment.path.empty())source=loadEnvironmentImage(view.environment);
  else{source.width=source.height=1;source.rgba16f={environmentFloatToHalf(.1F),environmentFloatToHalf(.15F),environmentFloatToHalf(.25F),environmentFloatToHalf(1)};}
  if(source.projection==EnvironmentProjection::CubeFaces)throw std::invalid_argument("Sky pass requires an equirectangular environment");
  const auto size=source.rgba16f.size()*sizeof(std::uint16_t);auto staging=allocator_->createBuffer(size,VK_BUFFER_USAGE_TRANSFER_SRC_BIT,true);
  try{
   std::memcpy(staging.mapped,source.rgba16f.data(),size);allocator_->flush(staging,0,size);
   image_=allocator_->createImage2D(source.width,source.height,VK_FORMAT_R16G16B16A16_SFLOAT,VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT);
   rhi_->transitionImageLayout(image_,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1);
   rhi_->copyBufferToImage(staging,image_,source.width,source.height);
   rhi_->transitionImageLayout(image_,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,1);
  }catch(...){allocator_->destroyBuffer(staging);throw;}
  allocator_->destroyBuffer(staging);view_=rhi_->createImageView(image_.image,VK_FORMAT_R16G16B16A16_SFLOAT,VK_IMAGE_ASPECT_COLOR_BIT,1);
  rhi::SamplerDesc sampler;sampler.addressV=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;sampler_=rhi_->createSampler(sampler);
  setLayout_=rhi_->createDescriptorSetLayout({{0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT},{1,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT}});
  const auto slots = device.maxFramesInFlight;
  pool_=rhi_->createDescriptorPool({{{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,slots},{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,slots}},slots});
  sets_=rhi_->allocateDescriptorSets(pool_,setLayout_,slots);
  for(auto set:sets_){uniforms_.push_back(allocator_->createBuffer(sizeof(Uniform),VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,true));rhi_->writeDescriptorBuffer({set,0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,uniforms_.back().buffer,sizeof(Uniform)});rhi_->writeDescriptorImage({set,1,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,view_,sampler_,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});}
  layout_=rhi_->createPipelineLayout(setLayout_,nullptr);
  const FullscreenTriangle triangle(*rhi_, std::filesystem::u8path(view.shaderDirectory));
  if (settings_.material) {
      material_ = std::make_unique<SkyMaterialGpu>(*rhi_, *allocator_);
      material_->load(*settings_.material, slots);
      materialPipeline_ = triangle.create("sky_material.frag.spv",
          triangle.target(material_->layout(), view.sceneRenderPass, sceneColorAttachmentCount(view)));
  }
  pipeline_ = triangle.create("sky.frag.spv", triangle.target(layout_, view.sceneRenderPass, sceneColorAttachmentCount(view)));
 }catch(...){release();throw;}
}
void SkyPass::resize(const RenderViewContext& view) {
 aspect_ = static_cast<float>(view.renderExtent.width) / static_cast<float>(std::max(view.renderExtent.height, 1U));
}
void SkyPass::update(const SceneFrameData& f){
 frame_=f.currentFrame;if(f.renderSettings)settings_=f.renderSettings->sky;
 const auto& camera=f.camera.view;const auto forward=normalize(subtract(camera.target,camera.position));const auto right=normalize(cross(forward,camera.up));const auto up=cross(right,forward);
 const float scale=camera.projection==CameraProjectionKind::Orthographic?0.F:std::tan(camera.fov*.5F);
 Uniform uniform;for(unsigned i=0;i<3;++i){uniform.right[i]=right[i]*scale*aspect_;uniform.up[i]=up[i]*scale;uniform.forward[i]=forward[i];uniform.color[i]=settings_.color[i];}
 const auto shift=cameraProjectionRayOffset(camera,right,up,scale*aspect_,scale);for(unsigned i=0;i<3;++i)uniform.forward[i]+=shift[i];
 if (settings_.mode == SkyMode::Procedural && scale > 0.F && f.sceneSnapshot)
     writeSkyLayer(*f.sceneSnapshot, uniform.right, uniform.up, uniform.color, uniform.detail,
                   f.simulationPresentationSeconds.value_or(f.timeSeconds), f.skyDetailTier);
 uniform.parameters={static_cast<float>(settings_.mode),settings_.intensity,settings_.rotationDegrees*.01745329252F,0};
 if (material_) {
     material_->update(frame_, settings_.material.get(), uniform, camera.farPlane);
     if (material_->active(frame_)) return;
 }
 auto& buffer=uniforms_.at(frame_);std::memcpy(buffer.mapped,&uniform,sizeof(uniform));allocator_->flush(buffer,0,sizeof(uniform));
}
void SkyPass::draw(rhi::ICommandRecorder& cmd) {
    if (material_ && material_->active(frame_)) {
        material_->draw(cmd, frame_, materialPipeline_);
        return;
    }
    cmd.bindPipeline(pipeline_);
    cmd.bindDescriptorSet(layout_, sets_.at(frame_));
    cmd.draw(3);
}
void SkyPass::release(){
 if(!rhi_||!allocator_)return;
 if (materialPipeline_) rhi_->destroyPipeline(materialPipeline_);
 materialPipeline_ = VK_NULL_HANDLE;
 material_.reset();
 rhi_->destroyPipeline(pipeline_);rhi_->destroyPipelineLayout(layout_);rhi_->destroyDescriptorPool(pool_);rhi_->destroyDescriptorSetLayout(setLayout_);
 pipeline_=VK_NULL_HANDLE;layout_=VK_NULL_HANDLE;pool_=VK_NULL_HANDLE;setLayout_=VK_NULL_HANDLE;
 for(auto& buffer:uniforms_)allocator_->destroyBuffer(buffer);uniforms_.clear();sets_.clear();
 rhi_->destroySampler(sampler_);rhi_->destroyImageView(view_);sampler_=VK_NULL_HANDLE;view_=VK_NULL_HANDLE;allocator_->destroyImage(image_);
}
}
