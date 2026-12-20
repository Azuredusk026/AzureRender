#pragma once
#include "rhi/Rhi.hpp"
#include "render/ComputePass.hpp"
#include "rhi/IGpuAllocator.hpp"
#include "render/ObjectShadow.hpp"
#include <cstring>
#include <memory>

namespace azurerender {
// Conservative depth bounds. The owning renderer retires frame fences before destruction.
class ShadowTileBounds final {
    rhi::IRhi& backend_;
    VkDescriptorSetLayout setLayout_{};
    VkDescriptorPool pool_{};
    VkDescriptorSet set_{};
    VkPipelineLayout layout_{};
    VkPipeline pipeline_{};
    rhi::GpuBuffer buffer_{};
    unsigned tiles_{};
    unsigned objectCapacity_{};
    unsigned tilesPerGroup_=1;
public:
    explicit ShadowTileBounds(rhi::IRhi& backend):backend_(backend){}
    ShadowTileBounds(const ShadowTileBounds&)=delete;
    ~ShadowTileBounds(){release();}
    void initialize(const std::vector<char>& code,VkImageView depth,VkSampler sampler,unsigned extent,unsigned objectCapacity=0,unsigned tilesPerGroup=1){
        if(tiles_||!extent||extent%8||objectCapacity>kObjectShadowCapacity||(tilesPerGroup!=1&&tilesPerGroup!=8))throw std::invalid_argument("Shadow bounds require an empty owner, valid object capacity and a multiple-of-8 atlas");
        try{
            tiles_=extent/8;objectCapacity_=objectCapacity;tilesPerGroup_=tilesPerGroup;
            const auto size=objectCapacity_?objectRecordsOffset()+sizeof(ObjectShadowGpuHeader)+objectCapacity_*sizeof(ObjectShadowGpuRecord):depthBoundsBytes();
            buffer_=backend_.allocator().createBuffer(size,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,true);
            if (objectCapacity_) writeObjectPages({});
            setLayout_=backend_.createDescriptorSetLayout({{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_COMPUTE_BIT},{1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT}});
            rhi::DescriptorPoolDesc pool;pool.sizes={{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1},{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1}};pool.maxSets=1;
            pool_=backend_.createDescriptorPool(pool);set_=backend_.allocateDescriptorSets(pool_,setLayout_,1).front();
            backend_.writeDescriptorImage({set_,0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,depth,sampler,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL});
            backend_.writeDescriptorBuffer({set_,1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,buffer_.buffer,buffer_.size});
            layout_=backend_.createPipelineLayout(setLayout_,nullptr);
            pipeline_ = createComputePipelineFromCode(backend_, layout_, code);
        }catch(...){release();throw;}
    }
    void record(rhi::ICommandRecorder& commands)const{
        if(!pipeline_)throw std::logic_error("Shadow bounds are not initialized");
        commands.bindComputePipeline(pipeline_);commands.bindComputeDescriptorSet(layout_,set_);commands.dispatch((tiles_+tilesPerGroup_-1)/tilesPerGroup_,tiles_,1);
    }
    unsigned tilesPerGroup()const noexcept{return tilesPerGroup_;}
    const rhi::GpuBuffer& buffer()const{return buffer_;}
    VkDeviceSize depthBoundsBytes()const{return VkDeviceSize(tiles_)*tiles_*2*sizeof(float);}
    VkDeviceSize objectRecordsOffset()const{return (depthBoundsBytes()+15)&~VkDeviceSize(15);}
    void writeObjectPages(const std::vector<ObjectShadowPage>& pages) {
        if (!buffer_.mapped || pages.size() > objectCapacity_)
            throw std::invalid_argument("Object shadow record upload exceeds initialized capacity");
        if (!objectCapacity_) return;

        const auto offset = objectRecordsOffset();
        auto* target = static_cast<unsigned char*>(buffer_.mapped) + offset;
        ObjectShadowGpuHeader header;
        header.count = static_cast<std::uint32_t>(pages.size());
        header.capacity = objectCapacity_;
        std::memcpy(target, &header, sizeof(header));
        target += sizeof(header);

        // The atlas also owns CPU-only transforms. Pack just the GPU fields in page order.
        for (const auto& page : pages) {
            std::memcpy(target, &page.gpu, sizeof(page.gpu));
            target += sizeof(page.gpu);
        }
        const auto unused = objectCapacity_ - pages.size();
        if (unused) std::memset(target, 0, unused * sizeof(ObjectShadowGpuRecord));
        backend_.allocator().flush(buffer_, offset, buffer_.size - offset);
    }
private:
    void release(){
        if(pipeline_)backend_.destroyPipeline(pipeline_);if(layout_)backend_.destroyPipelineLayout(layout_);
        if(pool_)backend_.destroyDescriptorPool(pool_);if(setLayout_)backend_.destroyDescriptorSetLayout(setLayout_);
        backend_.allocator().destroyBuffer(buffer_);pipeline_={};layout_={};pool_={};setLayout_={};set_={};tiles_=0;objectCapacity_=0;tilesPerGroup_=1;
    }
};
}
