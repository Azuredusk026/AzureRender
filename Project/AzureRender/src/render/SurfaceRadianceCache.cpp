#include "SurfaceRadianceCache.hpp"
#include <stdexcept>
#include <algorithm>
namespace azurerender {
bool OpaqueRadianceCache::supportsShaders(const VkPhysicalDeviceSubgroupProperties& subgroup,
                                          bool primitiveIdentity, bool fragmentStorageAtomics) noexcept {
    constexpr auto required = VK_SUBGROUP_FEATURE_BASIC_BIT | VK_SUBGROUP_FEATURE_VOTE_BIT;
    return primitiveIdentity && fragmentStorageAtomics && (subgroup.supportedStages & VK_SHADER_STAGE_FRAGMENT_BIT)
        && (subgroup.supportedOperations & required) == required;
}

bool OpaqueRadianceCache::fits(VkExtent2D extent, unsigned slots, VkDeviceSize range,
                               std::uint64_t limit) noexcept {
    if (!extent.width || !extent.height || !slots || slots > 8) return false;
    const auto pixels = std::uint64_t(extent.width) * extent.height;
    return pixels <= range / kBytesPerPixel &&
           pixels <= std::min(limit, kMaximumBytes) / (kBytesPerPixel * slots);
}

struct OpaqueRadianceCache::Impl {
    struct Frame {
        rhi::GpuBuffer storage{};
        VkDescriptorSet clearSet{};
    };
    rhi::IRhi& backend;
    std::vector<Frame> frames;
    VkDescriptorSetLayout descriptors{};
    VkDescriptorPool pool{};
    VkPipelineLayout layout{};
    VkPipeline pipeline{};
    explicit Impl(rhi::IRhi& rhi) : backend(rhi) {}
    ~Impl() {
        if (pipeline) backend.destroyPipeline(pipeline);
        if (layout) backend.destroyPipelineLayout(layout);
        if (pool) backend.destroyDescriptorPool(pool);
        if (descriptors) backend.destroyDescriptorSetLayout(descriptors);
        for (auto& frame : frames) {
            if (frame.storage.buffer) backend.allocator().destroyBuffer(frame.storage);
        }
    }
};

OpaqueRadianceCache::OpaqueRadianceCache(rhi::IRhi& backend, VkExtent2D extent, unsigned slots,
                                         VkDeviceSize range, const std::vector<char>& clearShader,
                                         std::uint64_t limit)
    : impl_(std::make_unique<Impl>(backend)) {
    if (!fits(extent, slots, range, limit))
        throw std::invalid_argument("Opaque radiance storage exceeds the view or buffer budget");
    std::uint32_t magic = 0;
    if (clearShader.size() >= 4) std::memcpy(&magic, clearShader.data(), 4);
    if (clearShader.size() < 20 || clearShader.size() % 4 || magic != 0x07230203U)
        throw std::invalid_argument("Opaque radiance clear requires SPIR-V");
    auto& cache = *impl_;
    cache.descriptors = backend.createDescriptorSetLayout({
        {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT}});
    cache.layout = backend.createPipelineLayout(cache.descriptors, nullptr);
    const auto shader = backend.createShaderModule(clearShader);
    try {
        cache.pipeline = backend.createComputePipeline({shader, cache.layout});
    } catch (...) {
        backend.destroyShaderModule(shader);
        throw;
    }
    backend.destroyShaderModule(shader);
    rhi::DescriptorPoolDesc desc;
    desc.maxSets = slots;
    desc.sizes = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, slots}};
    cache.pool = backend.createDescriptorPool(desc);
    const auto sets = backend.allocateDescriptorSets(cache.pool, cache.descriptors, slots);
    const auto pixels = VkDeviceSize(extent.width) * extent.height;
    cache.frames.resize(slots);
    for (unsigned i = 0; i < slots; ++i) {
        auto& frame = cache.frames[i];
        frame.clearSet = sets.at(i);
        frame.storage = backend.allocator().createBuffer(
            pixels * kBytesPerPixel, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT, false);
        // The compute descriptor exposes only owners. Payload stays unreadable until claimed.
        backend.writeDescriptorBuffer({frame.clearSet, 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                       frame.storage.buffer, pixels * sizeof(std::uint32_t)});
    }
}

OpaqueRadianceCache::~OpaqueRadianceCache() = default;

const rhi::GpuBuffer& OpaqueRadianceCache::buffer(unsigned slot) const {
    return impl_->frames.at(slot).storage;
}

void OpaqueRadianceCache::recordClear(rhi::ICommandRecorder& commands, unsigned slot) const {
    const auto& frame = impl_->frames.at(slot);
    const auto& storage = frame.storage;
    commands.bufferBarrier({storage.buffer, 0, storage.size, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
        VK_ACCESS_SHADER_WRITE_BIT});
    commands.bindComputePipeline(impl_->pipeline);
    commands.bindComputeDescriptorSet(impl_->layout, frame.clearSet);
    const auto pixels = storage.size / kBytesPerPixel;
    commands.dispatch(static_cast<std::uint32_t>(std::min<VkDeviceSize>((pixels + 63) / 64, 65535)), 1, 1);
    commands.bufferBarrier({storage.buffer, 0, storage.size, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
        VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT});
}

void OpaqueRadianceCache::recordPublish(rhi::ICommandRecorder& commands, unsigned slot) const {
    const auto& storage = buffer(slot);
    commands.bufferBarrier({storage.buffer, 0, storage.size, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT});
}

namespace {constexpr VkImageUsageFlags usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT;}
bool SurfaceRadianceCache::supported(rhi::IRhi& backend,VkExtent2D extent,unsigned slots,std::uint64_t byteLimit){
    if(!extent.width||!extent.height||!slots||slots>8)return false;
    const auto pixels=std::uint64_t(extent.width)*extent.height;
    if(pixels>byteLimit/(64ULL*slots))return false;
    for(auto format:{VK_FORMAT_R32G32B32A32_SFLOAT,VK_FORMAT_R32G32B32A32_UINT})
        if(!backend.supportsSampledImage(format,false)||!(backend.imageSampleCounts(format,usage)&VK_SAMPLE_COUNT_1_BIT))return false;
    return true;
}
SurfaceRadianceCache::SurfaceRadianceCache(rhi::IRhi& backend,VkExtent2D extent,unsigned slots,std::uint64_t byteLimit,bool diagnostics,bool selection,unsigned drawCapacity,unsigned diagnosticRecordCapacity):rhi_(backend),diagnosticRecordCapacity_(diagnosticRecordCapacity),drawCapacity_(drawCapacity){
    if(diagnosticRecordCapacity>16||(!diagnostics&&diagnosticRecordCapacity))throw std::invalid_argument("Capture requires diagnostics and at most sixteen records");
    statisticsFrameBytes_=diagnosticRecordCapacity?4ULL*(7+diagnosticRecordCapacity*12):24;
    diagnosticRecords_.reserve(diagnosticRecordCapacity);
    if(drawCapacity>65536||(!selection&&drawCapacity))throw std::invalid_argument("Draw predicates require selection and a capacity within 65536");
    if(!supported(backend,extent,slots,byteLimit))throw std::invalid_argument("Surface radiance cache exceeds format or byte capabilities");
    try{
        textures_.resize(slots);
        for(auto& frame:textures_)for(unsigned kind=0;kind<kAttachments;++kind){auto& t=frame[kind];
            t.image=backend.allocator().createImage2D(extent.width,extent.height,format(kind),usage);
            t.view=backend.createImageView(t.image.image,format(kind),VK_IMAGE_ASPECT_COLOR_BIT,1);
        }
        rhi::SamplerDesc sampler;sampler.filter=VK_FILTER_NEAREST;sampler.mipmapLinear=false;
        sampler.addressU=sampler.addressV=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;sampler_=backend.createSampler(sampler);
        bytes_=std::uint64_t(extent.width)*extent.height*64*slots;
        if(diagnostics){
            statisticsFrames_.resize(slots);
            for(auto& frame:statisticsFrames_){
                frame.buffer=backend.allocator().createBuffer(statisticsFrameBytes_,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,true);
                if(!frame.buffer.mapped)throw std::runtime_error("Radiance statistics require mapped frame storage");
                std::memset(frame.buffer.mapped,0,static_cast<std::size_t>(frame.buffer.size));backend.allocator().flush(frame.buffer,0,frame.buffer.size);
            }
        }
        if(selection){
            selectionFrames_.resize(slots);const std::uint32_t fallback=1;
            for(auto& frame:selectionFrames_){
                frame.buffer=backend.allocator().createBuffer(4ULL*(drawCapacity?drawCapacity+6:1),VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,true);
                if(!frame.buffer.mapped)throw std::runtime_error("Radiance selection requires mapped frame predicates");
                std::memset(frame.buffer.mapped,0,static_cast<std::size_t>(frame.buffer.size));
                std::memcpy(frame.buffer.mapped,&fallback,4);backend.allocator().flush(frame.buffer,0,frame.buffer.size);
            }
        }
    }catch(...){clear();throw;}
}
SurfaceRadianceCache::~SurfaceRadianceCache(){clear();}
void SurfaceRadianceCache::beginStatisticsFrame(unsigned slot){
    if(!statisticsEnabled())return;
    auto& frame=statisticsFrames_.at(slot);
    if(frame.recorded){
        rhi_.allocator().invalidate(frame.buffer,0,frame.buffer.size);std::array<std::uint32_t,6> words{};
        std::memcpy(words.data(),frame.buffer.mapped,24);
        if(words[5]&2U){
            statistics_.producerStores+=words[0];statistics_.consumerVisits+=words[1];statistics_.eligibleRequests+=words[2];
            statistics_.pixelMatches+=words[3];statistics_.quadMatches+=words[4];++statistics_.frames;
            statistics_.overflow|=(words[5]&1U)!=0;
            if(diagnosticRecordCapacity_){
                std::memcpy(&lastDiagnosticAttempts_,static_cast<const char*>(frame.buffer.mapped)+24,4);
                diagnosticRecords_.resize(std::min(lastDiagnosticAttempts_,diagnosticRecordCapacity_));
                if(!diagnosticRecords_.empty())std::memcpy(diagnosticRecords_.data(),static_cast<const char*>(frame.buffer.mapped)+28,diagnosticRecords_.size()*48);
            }
        }
    }
    std::memset(frame.buffer.mapped,0,static_cast<std::size_t>(frame.buffer.size));rhi_.allocator().flush(frame.buffer,0,frame.buffer.size);frame.recorded=false;
}
void SurfaceRadianceCache::recordStatisticsReady(rhi::ICommandRecorder& commands,unsigned slot){
    if(!statisticsEnabled())return;
    auto& frame=statisticsFrames_.at(slot);
    commands.bufferBarrier({frame.buffer.buffer,0,frame.buffer.size,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
        VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_HOST_READ_BIT});frame.recorded=true;
}
void SurfaceRadianceCache::beginSelectionFrame(unsigned slot,bool permitted,unsigned drawCount){
    if(drawCount>drawCapacity_)throw std::length_error("Selection draw count exceeds predicate capacity");
    if(!selectionEnabled())return;auto& frame=selectionFrames_.at(slot);
    if(frame.recorded){
        rhi_.allocator().invalidate(frame.buffer,0,drawCapacity_?24:4);std::uint32_t fallback=1;std::memcpy(&fallback,frame.buffer.mapped,4);
        if(drawCapacity_&&(fallback&2U)){std::array<std::uint32_t,6> words{};std::memcpy(words.data(),frame.buffer.mapped,24);
            selectionStatistics_.lastGlobalReasons=fallback&~3U;selectionStatistics_.lastFastDraws=words[2];selectionStatistics_.lastFullDraws=words[3];
            selectionStatistics_.fastDraws+=words[2];selectionStatistics_.fullDraws+=words[3];
            selectionStatistics_.lastFastWitnesses=words[4];selectionStatistics_.lastFullWitnesses=words[5];
            selectionStatistics_.fastWitnesses+=words[4];selectionStatistics_.fullWitnesses+=words[5];}
        if(fallback&2U){++selectionStatistics_.frames;selectionStatistics_.lastFallback=(fallback&1U)!=0;
            if(fallback&1U)++selectionStatistics_.fullFrames;else ++selectionStatistics_.fastFrames;}
    }
    const std::uint32_t fallback=permitted?0U:1U;
    const auto resetBytes=drawCapacity_?4ULL*(6+drawCount):4ULL;
    std::memset(frame.buffer.mapped,0,static_cast<std::size_t>(resetBytes));std::memcpy(frame.buffer.mapped,&fallback,4);
    if(drawCapacity_)std::memcpy(static_cast<char*>(frame.buffer.mapped)+4,&drawCount,4);
    rhi_.allocator().flush(frame.buffer,0,resetBytes);frame.recorded=false;
}
void SurfaceRadianceCache::recordSelectionReady(rhi::ICommandRecorder& commands,unsigned slot){
    if(!selectionEnabled())return;auto& frame=selectionFrames_.at(slot);
    commands.bufferBarrier({frame.buffer.buffer,0,drawCapacity_?24ULL:4ULL,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
        VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_HOST_READ_BIT});frame.recorded=true;
}
void SurfaceRadianceCache::clear() noexcept {
    for(auto& frame:selectionFrames_)rhi_.allocator().destroyBuffer(frame.buffer);
    selectionFrames_.clear();selectionStatistics_={};
    for(auto& frame:statisticsFrames_)rhi_.allocator().destroyBuffer(frame.buffer);
    statisticsFrames_.clear();statistics_={};diagnosticRecords_.clear();lastDiagnosticAttempts_=0;
    if(sampler_)rhi_.destroySampler(sampler_);sampler_=VK_NULL_HANDLE;
    for(auto& frame:textures_)for(auto& texture:frame){if(texture.view)rhi_.destroyImageView(texture.view);rhi_.allocator().destroyImage(texture.image);texture={};}
    textures_.clear();bytes_=0;
}
}
