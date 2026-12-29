#include "render/PlanarReflectionGpu.hpp"

#include "resources/BinaryFile.hpp"
#include "assets/GltfLoader.hpp"
#include <algorithm>
#include <cmath>

namespace azurerender {
namespace {
constexpr auto stages=VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT;
constexpr auto colorFormat=VK_FORMAT_R32G32B32A32_SFLOAT;
}

PlanarReflectionGpu::PlanarReflectionGpu(rhi::IRhi& backend,std::size_t frames,VkExtent2D extent,
                                         VkFormat depth,const scene::PlanarReflector& plane):rhi_(backend) {
    PlanarReflectionView::validate(plane);
    if(!frames || frames>4 || !extent.width || !extent.height || depth==VK_FORMAT_UNDEFINED)
        throw std::invalid_argument("Invalid planar target configuration");
    const auto scaled=[&](unsigned n) {return std::max(1u,static_cast<unsigned>(std::ceil(n*double(plane.resolutionScale))));};
    extent_={scaled(extent.width),scaled(extent.height)};
    constexpr auto usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_STORAGE_BIT;
    if(!rhi_.supportsStorageImage(colorFormat) ||
       !(rhi_.imageSampleCounts(colorFormat,usage)&VK_SAMPLE_COUNT_1_BIT))
        throw std::runtime_error("Planar views require an HDR storage color attachment");
    constexpr std::uint64_t maxPixels=8388608;
    if(std::uint64_t(extent_.width)*extent_.height>maxPixels/frames)
        throw std::invalid_argument("Planar reflection target exceeds pixel budget");
    frames_.resize(frames);
    try {
        rhi::RenderPassDesc desc;
        desc.attachments={{colorFormat,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_GENERAL,true,true,false},
            {depth,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,true,false,true}};
        desc.depthAttachment=1;
        desc.externalReadDependency=true;
        pass_=rhi_.createRenderPass(desc);
        for(auto& f:frames_) {
            f.color=rhi_.allocator().createImage2D(extent_.width,extent_.height,colorFormat,usage);
            f.depth=rhi_.allocator().createImage2D(extent_.width,extent_.height,depth,
                                                  VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
            f.colorView=rhi_.createImageView(f.color.image,colorFormat,VK_IMAGE_ASPECT_COLOR_BIT,1);
            const auto aspect=VK_IMAGE_ASPECT_DEPTH_BIT |
                ((depth==VK_FORMAT_D24_UNORM_S8_UINT || depth==VK_FORMAT_D32_SFLOAT_S8_UINT ||
                  depth==VK_FORMAT_D16_UNORM_S8_UINT) ? VK_IMAGE_ASPECT_STENCIL_BIT : 0u);
            f.depthView=rhi_.createImageView(f.depth.image,depth,aspect,1);
            f.framebuffer=rhi_.createFramebuffer({pass_,{f.colorView,f.depthView},extent_.width,extent_.height});
        }
    } catch(...) { release(); throw; }
}

void PlanarReflectionGpu::initialize(const std::string& shaders,const SceneSetLayouts& sets,bool bindless) {
    if(pipeline_) return;
    VkShaderModule vs{},fs{};
    try {
        rhi::PushConstantRangeDesc range{stages,sizeof(Push)};
        layout_=rhi_.createPipelineLayoutForSets(sets.data(),static_cast<unsigned>(sets.size()),&range);
        vs=rhi_.createShaderModule(readBinaryFile(shaders+"/planar_scene.vert.spv"));
        fs=rhi_.createShaderModule(readBinaryFile(shaders+
            (bindless?"/planar_scene_bindless.frag.spv":"/planar_scene.frag.spv")));
        rhi::GraphicsPipelineDesc pipeline;
        pipeline.vertexShader=vs; pipeline.fragmentShader=fs;
        pipeline.layout=layout_;pipeline.renderPass=pass_;
        pipeline.colorAttachmentCount=1;
        // The reflected view reverses handedness. Keep double-sided architectural
        // surfaces and use the explicit world clip plane for sidedness.
        pipeline.cullMode=VK_CULL_MODE_NONE;
        pipeline.vertexStride=sizeof(AssetVertex);
        pipeline.vertexAttributes={
            {0,VK_FORMAT_R32G32B32_SFLOAT,offsetof(AssetVertex,position)},
            {1,VK_FORMAT_R32G32B32_SFLOAT,offsetof(AssetVertex,normal)},
            {3,VK_FORMAT_R32G32_SFLOAT,offsetof(AssetVertex,texcoord)},
            {4,VK_FORMAT_R32G32B32A32_UINT,offsetof(AssetVertex,joints)},
            {5,VK_FORMAT_R32G32B32A32_SFLOAT,offsetof(AssetVertex,weights)},
            {6,VK_FORMAT_R32G32B32_SFLOAT,offsetof(AssetVertex,morph0)},
            {7,VK_FORMAT_R32G32B32_SFLOAT,offsetof(AssetVertex,morph1)}};
        pipeline_=rhi_.createGraphicsPipeline(pipeline);
    } catch(...) {
        if(fs)rhi_.destroyShaderModule(fs);
        if(vs)rhi_.destroyShaderModule(vs);
        throw;
    }
    rhi_.destroyShaderModule(fs);
    rhi_.destroyShaderModule(vs);
}

void PlanarReflectionGpu::append(Draws& list,const Inputs& input,const LoadedAsset& mesh,std::size_t key,
                                  const internal::Matrix4& model,std::uint32_t jointBase,
                                  const std::array<float,2>& morph) const {
    const auto& range=input.materials.range(key);
    const auto& streams=input.meshes.at(key);
    for(const auto& primitive:mesh.primitives) {
        const auto& mat=mesh.materials.at(primitive.materialIndex);
        if(!primitive.indexCount || mat.alphaMode==AssetAlphaMode::Blend ||
           mat.materialClass==AssetMaterialClass::Overlay || mat.showcasePlatform>.5F) continue;
        const float opacity=planarNodeOpacity(input.opacities,input.instance,primitive.nodeIndex);
        if (opacity==0.F) continue;
        const auto set=input.descriptors.at(input.slot,range.first+primitive.materialIndex);
        const auto texture=range.textureBase+primitive.materialIndex*SceneMaterialTable::materialSlots;
        const auto cutoff=mat.alphaMode==AssetAlphaMode::Mask?mat.alphaCutoff:0.F;
        const bool unlit=(mat.materialFeatures&MaterialFeatureUnlitSurface)!=0;
        Push push{model,{jointBase,texture,unlit?1u:0u,input.radiance?1u:0u},
                  {morph[0],morph[1],cutoff,mat.emissiveStrength},{opacity,0.F,0.F,0.F}};
        list.push_back({streams.vertices.buffer,streams.indices.buffer,set,input.frame,
                        primitive.indexCount,primitive.firstIndex,push});
    }
}

rhi::RenderPassBeginDesc PlanarReflectionGpu::begin(std::size_t slot) const {
    rhi::RenderPassBeginDesc out{pass_,frames_.at(slot).framebuffer,extent_,{}};
    out.clearValues.resize(2);
    out.clearValues[0].color={{0,0,0,0}};
    out.clearValues[1].depthStencil={1,0};
    return out;
}

void PlanarReflectionGpu::record(rhi::ICommandRecorder& cmd,const Draws& draws) const {
    if(draws.empty())return;
    cmd.setViewport(static_cast<float>(extent_.width),static_cast<float>(extent_.height));
    cmd.setScissor(extent_);
    cmd.bindPipeline(pipeline_);
    VkDescriptorSet descriptor{};
    VkBuffer vertices{};
    for(const auto& d:draws) {
        if(vertices!=d.vertices) {
            cmd.bindVertexBuffer(d.vertices,0);
            cmd.bindIndexBuffer(d.indices,0);
            vertices=d.vertices;
        }
        if(descriptor!=d.set) {
            d.frame.bind(cmd,layout_,d.set);
            descriptor=d.set;
        }
        cmd.pushConstants(layout_,stages,0,&d.push,sizeof(Push));
        cmd.drawIndexed(d.count,d.first);
    }
}

void PlanarReflectionGpu::release() noexcept {
    if(pipeline_)rhi_.destroyPipeline(pipeline_);
    if(layout_)rhi_.destroyPipelineLayout(layout_);
    for(auto& f:frames_) {
        if(f.framebuffer)rhi_.destroyFramebuffer(f.framebuffer);
        if(f.colorView)rhi_.destroyImageView(f.colorView);
        if(f.depthView)rhi_.destroyImageView(f.depthView);
        if(f.color.image)rhi_.allocator().destroyImage(f.color);
        if(f.depth.image)rhi_.allocator().destroyImage(f.depth);
    }
    if(pass_)rhi_.destroyRenderPass(pass_);
}
} // namespace azurerender
