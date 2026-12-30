#include "render/SampledTextureCache.hpp"
#include "foundation/ImmutableBytes.hpp"
#include "rhi/NullRhi.hpp"

#include <algorithm>
#include <cstring>
#include <functional>
#include <future>
#include <type_traits>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

using namespace azurerender;
void require(bool value,const char* message) { if(!value)throw std::runtime_error(message); }
template<class F> void reject(F operation) {
    bool rejected=false;try { operation(); }catch(const std::exception&) { rejected=true; }
    require(rejected,"Invalid or failed texture request must be rejected");
}
std::vector<std::uint8_t> checker() {
    return {0,0,0,255,255,255,255,255,255,255,255,255,0,0,0,255};
}
SampledTextureUpload request() {
    SampledTextureUpload result;result.width=result.height=2;return result;
}

// The adapter injects a failure after image/view creation. Actual recording,
// upload storage, handles and allocation accounting remain the existing RHI.
class SamplerFailureRhi final : public rhi::IRhi {
public:
    rhi::NullRhi backend;
    bool failSampler=true;
    bool mappedViews=false;
    VkFormat blockedFormat=VK_FORMAT_UNDEFINED,mappedFormat=VK_FORMAT_UNDEFINED;
    VkComponentMapping mapping{};
    bool supportsSampledImageViewMapping()const noexcept override {return mappedViews;}
    VkImageView createMappedSampledImageView(VkImage image,VkFormat format,unsigned levels,const VkComponentMapping& value) override {
        mappedFormat=format;mapping=value;
        return backend.createImageView(image,format,VK_IMAGE_ASPECT_COLOR_BIT,levels);
    }
    rhi::IGpuAllocator& allocator() override { return backend.allocator(); }
    bool supportsSampledImage(VkFormat f,bool linear)const override {return f!=blockedFormat&&backend.supportsSampledImage(f,linear);}
    void copyBuffer(const rhi::GpuBuffer& a,const rhi::GpuBuffer& b,VkDeviceSize s)override {backend.copyBuffer(a,b,s);}
    void transitionImageLayout(const rhi::GpuImage& a,VkImageLayout b,VkImageLayout c,unsigned d)override {backend.transitionImageLayout(a,b,c,d);}
    void copyBufferToImage(const rhi::GpuBuffer& a,const rhi::GpuImage& b,unsigned w,unsigned h,unsigned l,unsigned bytes)override {backend.copyBufferToImage(a,b,w,h,l,bytes);}
    void clearImage(const rhi::GpuImage& image)override {backend.clearImage(image);}
    void generateMipmaps(const rhi::GpuImage& i,VkFormat f,unsigned w,unsigned h,unsigned l)override {backend.generateMipmaps(i,f,w,h,l);}
    VkImageView createImageView(VkImage i,VkFormat f,VkImageAspectFlags a,unsigned l,unsigned b=0,VkImageViewType t=VK_IMAGE_VIEW_TYPE_2D,unsigned layers=1)override {return backend.createImageView(i,f,a,l,b,t,layers);}
    void destroyImageView(VkImageView value)override {backend.destroyImageView(value);}
    VkSampler createSampler(const rhi::SamplerDesc& desc)override {if(failSampler)throw std::runtime_error("Injected sampler creation failure");return backend.createSampler(desc);}
    void destroySampler(VkSampler value)override {backend.destroySampler(value);}
    void executeOneShot(const std::function<void(rhi::ICommandRecorder&)>& record)override {backend.executeOneShot(record);}
#define UNUSED_RHI_RESULT(type,name,args) type name args override {throw std::logic_error("Unexpected RHI operation: " #name);}
#define UNUSED_RHI_VOID(name,args) void name args override {throw std::logic_error("Unexpected RHI operation: " #name);}
    UNUSED_RHI_RESULT(VkShaderModule,createShaderModule,(const std::vector<char>&))
    UNUSED_RHI_VOID(destroyShaderModule,(VkShaderModule))
    UNUSED_RHI_RESULT(VkPipelineLayout,createPipelineLayout,(VkDescriptorSetLayout,const rhi::PushConstantRangeDesc*))
    UNUSED_RHI_VOID(destroyPipelineLayout,(VkPipelineLayout))
    UNUSED_RHI_RESULT(VkPipeline,createComputePipeline,(const rhi::ComputePipelineDesc&))
    UNUSED_RHI_RESULT(VkPipeline,createGraphicsPipeline,(const rhi::GraphicsPipelineDesc&))
    UNUSED_RHI_VOID(destroyPipeline,(VkPipeline))
    UNUSED_RHI_RESULT(VkDescriptorSetLayout,createDescriptorSetLayout,(const std::vector<rhi::DescriptorBindingDesc>&))
    UNUSED_RHI_VOID(destroyDescriptorSetLayout,(VkDescriptorSetLayout))
    UNUSED_RHI_RESULT(VkDescriptorPool,createDescriptorPool,(const rhi::DescriptorPoolDesc&))
    UNUSED_RHI_VOID(destroyDescriptorPool,(VkDescriptorPool))
    UNUSED_RHI_RESULT(std::vector<VkDescriptorSet>,allocateDescriptorSets,(VkDescriptorPool,VkDescriptorSetLayout,unsigned))
    UNUSED_RHI_VOID(writeDescriptorImage,(const rhi::DescriptorImageWrite&))
    UNUSED_RHI_VOID(writeDescriptorImageArray,(const rhi::DescriptorImageArrayWrite&))
    UNUSED_RHI_VOID(writeDescriptorBuffer,(const rhi::DescriptorBufferWrite&))
    UNUSED_RHI_RESULT(VkRenderPass,createRenderPass,(const rhi::RenderPassDesc&))
    UNUSED_RHI_VOID(destroyRenderPass,(VkRenderPass))
    UNUSED_RHI_RESULT(VkFramebuffer,createFramebuffer,(const rhi::FramebufferDesc&))
    UNUSED_RHI_VOID(destroyFramebuffer,(VkFramebuffer))
#undef UNUSED_RHI_RESULT
#undef UNUSED_RHI_VOID
};

void shared_resources() {
    rhi::NullRhi backend;backend.collectImageUploads=true;
    SampledTextureCache cache(backend.allocator(),backend);
    const auto meshA=checker(),meshB=checker();
    auto upload=request();upload.semantic=TextureFilterSemantic::Srgb;
    const auto a=cache.acquire(meshA,upload),b=cache.acquire(meshB,upload);
    require(a.view&&a.sampler,"A texture request must return valid descriptor values");
    require(a.view==b.view&&a.sampler==b.sampler,"Independent resources with identical texture inputs must share native objects");
    require(backend.allocator().statistics().liveImages==1,"Shared content must have one GPU image allocation");
    require(backend.imageUploads.size()==1,"Shared content must upload once");
    const auto& pixels=backend.imageUploads.front().pixels;
    require(pixels.size()==20&&std::equal(meshA.begin(),meshA.end(),pixels.begin()),"All authored base pixels must survive sharing unchanged");
    require(pixels[16]==188&&pixels[17]==188&&pixels[18]==188&&pixels[19]==255,"Shared color texture keeps its full linear-space filtered mip chain");
    const auto stats=cache.statistics();
    require(stats.requests==2&&stats.hits==1&&stats.uniqueTextures==1,"Sharing statistics must count both consumers and one owner");
    require(stats.requestedBytes==40&&stats.residentBytes==20&&stats.retainedPixelBytes==16,"Logical byte statistics separate requests, GPU residency and retained identity bytes");
    cache.clear();cache.clear();
    require(backend.allocator().statistics().liveImages==0&&backend.allocator().statistics().liveBuffers==0,"Repeated clear must release each unique allocation exactly once");
    const auto views=std::count_if(backend.calls.begin(),backend.calls.end(),[](const auto& c){return c.name=="destroyImageView";});
    const auto samplers=std::count_if(backend.calls.begin(),backend.calls.end(),[](const auto& c){return c.name=="destroySampler";});
    require(views==1&&samplers==1,"Shared native views and samplers must be destroyed exactly once");
    require(cache.acquire(meshA,upload).view!=a.view,"Cleared cache must create fresh bindings on reuse");
}

void isolated_keys() {
    rhi::NullRhi backend;SampledTextureCache cache(backend.allocator(),backend);
    const auto pixels=checker();const auto original=request();const auto a=cache.acquire(pixels,original);
    auto check=[&](auto mutate){auto variant=original;mutate(variant);const auto b=cache.acquire(pixels,variant);require(a.view!=b.view,"Different effective texture inputs must not alias");};
    check([](auto& r){r.width=4;r.height=1;});
    check([](auto& r){r.format=VK_FORMAT_R8G8B8A8_SRGB;});
    check([](auto& r){r.mipLevels=1;});
    check([](auto& r){r.semantic=TextureFilterSemantic::Srgb;});
    check([](auto& r){r.semantic=TextureFilterSemantic::Normal;});
    check([](auto& r){r.semantic=TextureFilterSemantic::PackedNormal;});
    check([](auto& r){r.alphaCutoff=.5F;});
    check([](auto& r){r.sampler.filter=VK_FILTER_NEAREST;});
    check([](auto& r){r.sampler.addressU=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;});
    check([](auto& r){r.sampler.addressV=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;});
    check([](auto& r){r.sampler.addressW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;});
    check([](auto& r){r.sampler.mipmapLinear=false;});
    check([](auto& r){r.sampler.maxAnisotropy=4;});
    check([](auto& r){r.sampler.mipLodBias=-1;});
    check([](auto& r){r.sampler.magFilter=VK_FILTER_NEAREST;});
    auto edge=original;
    edge.sampler.addressU=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    const auto dark=cache.acquire(pixels,edge);
    edge.sampler.borderColor=VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    const auto light=cache.acquire(pixels,edge);
    require(light.sampler!=dark.sampler && cache.acquire(pixels,edge).sampler==light.sampler,
            "A depth border must not alias a transparent border");
    auto equivalent=original;equivalent.sampler.magFilter=VK_FILTER_LINEAR;
    require(cache.acquire(pixels,equivalent).view==a.view,"Equivalent effective magnification settings must share the texture binding");

    check([](auto& r){r.sampler.maxLod=0;});
    auto changed=pixels;changed[0]=1;
    require(cache.acquire(changed,original).view!=a.view,"A one-byte pixel change must never reuse stale texture content");
}

void hash_collision() {
    rhi::NullRhi backend;SampledTextureCache cache(backend.allocator(),backend);
    std::vector<std::uint8_t> a(8),b(8);
    // The second word cancels the first-word difference in the bucket state.
    const std::uint32_t firstWord=1,secondWord=(2166136261U*16777619U)^((2166136261U^1U)*16777619U);
    std::memcpy(b.data(),&firstWord,4);std::memcpy(b.data()+4,&secondWord,4);
    auto upload=request();upload.width=2;upload.height=1;upload.mipLevels=1;
    const auto first=cache.acquire(a,upload),second=cache.acquire(b,upload);
    require(first.view!=second.view,"Equal bucket hashes with distinct bytes must have different GPU images");
    require(cache.acquire(a,upload).view==first.view&&cache.acquire(b,upload).view==second.view,"A collision bucket must retain both exact content identities");
    require(cache.statistics().uniqueTextures==2&&cache.statistics().hits==2,"Collision buckets must count independent owners and exact hits");
}

void invalid_inputs() {
    rhi::NullRhi backend;SampledTextureCache cache(backend.allocator(),backend);auto upload=request();
    reject([&]{cache.acquire({},upload);});
    auto wrong=upload;wrong.width=0;reject([&]{cache.acquire(checker(),wrong);});
    wrong=upload;wrong.mipLevels=3;reject([&]{cache.acquire(checker(),wrong);});
    wrong=upload;wrong.alphaCutoff=2;reject([&]{cache.acquire(checker(),wrong);});
    wrong=upload;wrong.sampler.maxAnisotropy=0;reject([&]{cache.acquire(checker(),wrong);});
    wrong=upload;wrong.sampler.magFilter=static_cast<VkFilter>(999);reject([&]{cache.acquire(checker(),wrong);});
    wrong=upload;wrong.sampler.borderColor=VK_BORDER_COLOR_MAX_ENUM;
    reject([&]{cache.acquire(checker(),wrong);});
    reject([&]{backend.createSampler(wrong.sampler);});
    wrong=upload;wrong.sampler.mipLodBias=std::numeric_limits<float>::quiet_NaN();reject([&]{cache.acquire(checker(),wrong);});
    backend.unavailableSampledFormats.insert(upload.format);reject([&]{cache.acquire(checker(),upload);});
    require(backend.allocator().statistics().imageAllocations==0&&backend.allocator().statistics().bufferAllocations==0,"Invalid requests must fail before native allocation");
    require(cache.statistics().requests==0,"Rejected requests must not publish cache success statistics");
    backend.unavailableSampledFormats.clear();require(cache.acquire(checker(),upload).view!=VK_NULL_HANDLE,"Input rejection leaves the cache usable");
}

void complete_content_identity() {
    for(unsigned size=4;size<40;++size) {
        rhi::NullRhi backend;SampledTextureCache cache(backend.allocator(),backend);
        auto upload=request();upload.width=upload.height=upload.mipLevels=1;
        std::vector<std::uint8_t> pixels(size,37);
        const auto original=cache.acquire(pixels,upload);
        for(unsigned index=0;index<size;++index) {
            auto changed=pixels;changed[index]^=0x80;
            const auto distinct=cache.acquire(changed,upload);
            require(distinct.view!=original.view,"Every input byte must participate in exact content identity");
            require(cache.acquire(changed,upload).view==distinct.view,"Changed word and tail content must retain stable identity");
        }
        require(cache.acquire(pixels,upload).view==original.view,"All content variants must preserve the original binding");
        require(cache.statistics().uniqueTextures==size+1,"Every distinct content variant must retain an independent owner");
    }
}

void authored_mips() {
    rhi::NullRhi backend;backend.collectImageUploads=true;SampledTextureCache cache(backend.allocator(),backend);
    auto upload=request();upload.mipLevels=2;auto pixels=checker();pixels.insert(pixels.end(),{7,31,41,127});
    cache.acquire(pixels,upload);
    require(backend.imageUploads.size()==1&&backend.imageUploads[0].pixels==pixels,"Authored mip texels must retain their exact bytes");
    auto broken=pixels;broken.pop_back();reject([&]{cache.acquire(broken,upload);});
    upload.mipLevels=1;cache.acquire(pixels,upload);
    require(backend.imageUploads[1].pixels==checker(),"A single-level policy must upload exactly the authored base level");
    upload.mipLevels=2;cache.acquire(checker(),upload);
    require(backend.imageUploads[2].pixels==checker()&&backend.imageUploads[2].levels==1,"Base-only data must upload a single supplied level before RHI mip generation");
    require(std::count_if(backend.calls.begin(),backend.calls.end(),[](const auto& c){return c.name=="generateMipmaps";})==1,"Positive mip count with base-only data preserves the RHI generation path");
}

void failed_upload() {
    SamplerFailureRhi backend;SampledTextureCache cache(backend.allocator(),backend);
    reject([&]{cache.acquire(checker(),request());});
    require(backend.allocator().statistics().liveImages==0&&backend.allocator().statistics().liveBuffers==0,"Failed sampler creation must release partial image and staging allocations");
    require(cache.statistics().requests==0&&cache.statistics().uniqueTextures==0,"Failed upload must not publish an incomplete cache entry");
    backend.failSampler=false;const auto result=cache.acquire(checker(),request());
    require(result.view&&cache.statistics().uniqueTextures==1,"A failed upload must allow the identical request to recover");
}

void transferred_inputs() {
    SamplerFailureRhi backend;backend.backend.collectImageUploads=true;
    SampledTextureCache cache(backend.allocator(),backend);
    auto pixels=checker();const auto original=pixels;
    reject([&]{cache.acquire(std::move(pixels),request());});
    require(pixels==original,"Failed ownership transfer must retain the caller's input for recovery");
    backend.failSampler=false;
    const auto first=cache.acquire(std::move(pixels),request());
    require(pixels.empty()&&pixels.capacity()==0,"Successful unique upload must release the caller's pixel allocation");
    auto duplicate=original;
    const auto second=cache.acquire(std::move(duplicate),request());
    require(duplicate.empty()&&duplicate.capacity()==0,"An exact cache hit must release the redundant caller allocation");
    require(first.view==second.view&&first.sampler==second.sampler,"Transferred inputs must retain exact shared identity");
    // Sampler failure occurs after the first upload; only the successful
    // retry uploads again. Subsequent exact hits must add no transfers.
    require(backend.backend.imageUploads.size()==2&&backend.backend.imageUploads.back().pixels.size()==20
        &&std::equal(original.begin(),original.end(),backend.backend.imageUploads.back().pixels.begin()),
        "Transferred inputs must preserve the original base pixels and full mip chain");
    require(cache.acquire(original,request()).view==first.view&&original==checker(),
        "Borrowed inputs must remain unchanged and match transferred cache identities");
    require(cache.statistics().requests==3&&cache.statistics().hits==2
        &&cache.statistics().retainedPixelBytes==16,"Transferred ownership must retain one complete identity copy");
}

void sealed_bindings() {
    rhi::NullRhi backend;backend.collectImageUploads=true;
    SampledTextureCache cache(backend.allocator(),backend);
    const auto pixels=checker();const auto binding=cache.acquire(pixels,request());
    const auto before=cache.statistics();const auto live=backend.allocator().statistics();
    const auto calls=backend.calls.size();
    require(!cache.sealed(),"New caches accept complete identity comparisons");
    cache.seal();cache.seal();
    require(cache.sealed(),"Sealing is an explicit persistent state");
    const auto sealed=cache.statistics();
    require(sealed.retainedPixelBytes==0&&sealed.releasedIdentityBytes==pixels.size(),
        "Repeated sealing releases one identity allocation and preserves cumulative release bytes");
    require(sealed.requests==before.requests&&sealed.hits==before.hits
        &&sealed.uniqueTextures==before.uniqueTextures&&sealed.residentBytes==before.residentBytes,
        "Sealing preserves residency and acquisition statistics");
    require(backend.calls.size()==calls&&backend.allocator().statistics().liveImages==live.liveImages
        &&backend.allocator().statistics().liveImageBytes==live.liveImageBytes,
        "Sealing retains the exact GPU objects without backend operations");
    auto owned=pixels;const auto capacity=owned.capacity();
    reject([&]{cache.acquire(pixels,request());});
    reject([&]{cache.acquire(std::move(owned),request());});
    require(owned==pixels&&owned.capacity()==capacity,"Rejected sealed requests preserve input ownership");
    require(backend.calls.size()==calls&&cache.statistics().requests==before.requests
        &&cache.statistics().hashedPixelBytes==before.hashedPixelBytes,
        "Sealed requests reject before hashing, allocation or statistics mutation");
    cache.clear();
    require(!cache.sealed()&&cache.statistics().releasedIdentityBytes==0
        &&backend.allocator().statistics().liveImages==0,
        "Clear releases resident resources and starts a writable lifecycle");
    const auto next=cache.acquire(pixels,request());
    require(next.view!=binding.view&&next.sampler!=binding.sampler
        &&cache.statistics().retainedPixelBytes==pixels.size(),
        "A fresh lifecycle owns new bindings and full comparison bytes");
}

void sealed_empty_cache() {
    rhi::NullRhi backend;
    SampledTextureCache cache(backend.allocator(),backend);
    cache.seal();cache.seal();
    require(cache.sealed()&&cache.statistics().releasedIdentityBytes==0
        &&cache.statistics().retainedPixelBytes==0,"An empty cache can finish its write phase");
    reject([&]{cache.acquire(checker(),request());});
    require(backend.calls.empty(),"An empty sealed cache rejects without GPU operations");
    cache.clear();cache.clear();
    require(!cache.sealed(),"Repeated clear keeps the cache writable");
    cache.acquire(checker(),request());cache.seal();
    require(cache.statistics().releasedIdentityBytes==16,"Sealing after reuse accounts for actual identity bytes");
}

void compact_linear_channels() {
    SamplerFailureRhi r;r.failSampler=false;r.mappedViews=true;r.backend.collectImageUploads=true;
    SampledTextureCache cache(r.allocator(),r);
    auto u=request();u.mipLevels=1;
    const std::vector<std::uint8_t> original={255,10,20,255,255,30,40,255,255,50,60,255,255,70,80,255};
    auto pixels=original;auto first=cache.acquire(std::move(pixels),u);
    require(pixels.empty(),"Packed upload consumes input only on success");
    require(r.mappedFormat==VK_FORMAT_R8G8_UNORM&&r.mapping.r==VK_COMPONENT_SWIZZLE_ONE
        &&r.mapping.g==VK_COMPONENT_SWIZZLE_R&&r.mapping.b==VK_COMPONENT_SWIZZLE_G
        &&r.mapping.a==VK_COMPONENT_SWIZZLE_ONE,"Two independent channels preserve all RGBA components");
    require(r.backend.imageUploads.back().pixels==std::vector<std::uint8_t>({10,20,30,40,50,60,70,80}),"Packed upload preserves ordered texels");
    auto second=cache.acquire(original,u);require(first.view==second.view&&cache.statistics().hits==1,"Logical RGBA identity remains shared");
    require(cache.statistics().residentBytes==8&&cache.statistics().channelSavedBytes==8&&cache.statistics().compactedTextures==1,"Physical channel savings are accounted once");
    cache.seal();require(cache.statistics().releasedIdentityBytes==16,"Packed binding retains full comparison identity until seal");
}
void compact_mip_qualification() {
    SamplerFailureRhi r;r.failSampler=false;r.mappedViews=true;r.backend.collectImageUploads=true;
    SampledTextureCache cache(r.allocator(),r);auto u=request();u.mipLevels=2;
    std::vector<std::uint8_t> pixels={0,0,0,255,64,64,64,255,128,128,128,255,255,255,255,255,77,77,77,255};
    cache.acquire(pixels,u);require(r.mappedFormat==VK_FORMAT_R8_UNORM&&r.backend.imageUploads.back().pixels==std::vector<std::uint8_t>({0,64,128,255,77}),"Every authored mip uses the same exact channel mapping");
    cache.clear();r.mappedFormat=VK_FORMAT_UNDEFINED;pixels[17]=78;pixels[18]=79;
    cache.acquire(pixels,u);require(r.mappedFormat==VK_FORMAT_UNDEFINED&&cache.statistics().residentBytes==20,"A differing lower mip prevents channel loss");
    cache.clear();r.mappedFormat=VK_FORMAT_UNDEFINED;u.mipLevels=1;u.format=VK_FORMAT_R8G8B8A8_SRGB;
    pixels.resize(16);cache.acquire(pixels,u);require(r.mappedFormat==VK_FORMAT_UNDEFINED,"sRGB remains in its qualified full representation");
    cache.clear();u.format=VK_FORMAT_R8G8B8A8_UNORM;u.sampler.addressU=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    cache.acquire(pixels,u);require(r.mappedFormat==VK_FORMAT_UNDEFINED,"Border colour semantics retain full channels");
    cache.clear();u.sampler.addressU=VK_SAMPLER_ADDRESS_MODE_REPEAT;r.blockedFormat=VK_FORMAT_R8_UNORM;
    cache.acquire(pixels,u);require(r.mappedFormat==VK_FORMAT_UNDEFINED,"Unsupported compact formats retain RGBA");
    cache.clear();r.blockedFormat=VK_FORMAT_UNDEFINED;u.mipLevels=2;
    cache.acquire(pixels,u);require(r.mappedFormat==VK_FORMAT_UNDEFINED&&cache.statistics().residentBytes==20,"GPU-generated lower mips retain their qualified full representation");
}
void compact_failure_ownership() {
    SamplerFailureRhi r;r.mappedViews=true;SampledTextureCache cache(r.allocator(),r);
    auto u=request();u.mipLevels=1;auto pixels=checker();const auto original=pixels;const auto capacity=pixels.capacity();
    reject([&]{cache.acquire(std::move(pixels),u);});
    require(pixels==original&&pixels.capacity()==capacity&&cache.statistics().uniqueTextures==0
        &&cache.statistics().channelSavedBytes==0&&r.allocator().statistics().liveImages==0,"Packed upload failure preserves input, resources and counters");
}

void immutable_payload_roundtrip() {
    static_assert(!std::is_copy_constructible_v<ImmutableBytes>&&!std::is_copy_assignable_v<ImmutableBytes>);
    ImmutableBytePool pool;std::vector<std::uint8_t> source(128*1024,37);const auto original=source;
    auto a=pool.intern(source);require(source==original&&a->compressed()&&a->storedBytes()<source.size()/8,"Prepared payload compresses without changing its caller");
    require(a->read()==original&&a->equals(original),"Immutable compressed payload restores exact bytes");
    auto first=std::async(std::launch::async,[a]{return a->read();});
    auto second=std::async(std::launch::async,[a]{return a->read();});
    require(first.get()==original&&second.get()==original,"Independent reads restore one immutable payload concurrently");
    auto b=pool.intern(source);require(a==b&&pool.statistics().livePayloads==1,"Equal complete bytes share one immutable payload");
    source.back()=38;auto c=pool.intern(source);require(c!=a&&!c->equals(original)&&a->read()==original,"Independent source edits preserve earlier payloads");
    a.reset();b.reset();require(pool.statistics().livePayloads==1,"Weak pool does not retain abandoned payloads");
    c.reset();require(pool.statistics().storedBytes==0,"No live payload leaves no retained backing");
    std::vector<std::uint8_t> noise(128*1024);std::uint32_t state=0x6248a13f;
    for(auto& byte:noise){state^=state<<13;state^=state>>17;state^=state<<5;byte=static_cast<std::uint8_t>(state);}
    auto raw=pool.intern(noise);require(!raw->compressed()&&raw->read()==noise,"High-entropy bytes retain their complete raw representation");
}
void immutable_payload_collision() {
    ImmutableBytePool pool;
    std::vector<std::uint8_t> a={0,0,0,0,0,0,0,0};
    std::vector<std::uint8_t> b={1,0,0,0,147,1,0,1};
    // Construct a second word that cancels the changed first FNV word.
    const std::uint32_t prime=16777619U,seed=2166136261U;
    const auto w=std::uint32_t((seed*prime)^((seed^1U)*prime));std::memcpy(b.data()+4,&w,4);
    require(immutableBytesBucket(a)==immutableBytesBucket(b),"Fixture must exercise a real bucket collision");
    auto x=pool.intern(a),y=pool.intern(b);require(x!=y&&x->read()==a&&y->read()==b,"Complete bytes decide pool identity under collisions");
    auto empty=pool.intern({});require(empty->read().empty()&&!empty->compressed(),"Empty immutable payload is well defined");
    std::shared_ptr<const ImmutableBytes> retained;
    {ImmutableBytePool transient;retained=transient.intern(a);}
    require(retained->read()==a,"Payload lifetime is independent of its weak pool");
}
void prepared_cache_identity() {
    rhi::NullRhi backend;SampledTextureCache cache(backend.allocator(),backend);ImmutableBytePool pool;
    const auto pixels=checker();auto payload=pool.intern(pixels);auto u=request();u.mipLevels=1;
    auto a=cache.acquirePrepared(payload,u);auto b=cache.acquire(pixels,u);
    require(a.view==b.view&&cache.statistics().hits==1,"Prepared and vector inputs retain complete shared identity");
    require(cache.statistics().referencedPixelBytes==pixels.size()&&cache.statistics().copiedPixelBytes==0
        &&cache.statistics().retainedIdentityStorageBytes==payload->storedBytes(),"Prepared cache retains shared backing separately from logical identity");
    cache.clear();a=cache.acquire(pixels,u);b=cache.acquirePrepared(payload,u);
    require(a.view==b.view&&cache.statistics().hits==1,"Mixed sharing is independent of acquisition order");
    cache.seal();require(cache.statistics().retainedIdentityStorageBytes==0
        &&cache.statistics().releasedIdentityStorageBytes>=pixels.size(),"Sealing accounts for the released raw identity backing reference");
    const auto before=payload->read();reject([&]{cache.acquirePrepared(payload,u);});
    require(payload->read()==before&&pool.statistics().livePayloads==1,"Sealed cache preserves the independent immutable owner");
    cache.clear();reject([&]{cache.acquirePrepared(std::shared_ptr<const ImmutableBytes>{},u);});
    require(cache.statistics().requests==0,"Missing immutable input fails before publishing cache state");
}
void prepared_cache_failure() {
    SamplerFailureRhi r;SampledTextureCache cache(r.allocator(),r);ImmutableBytePool pool;auto data=checker();auto payload=pool.intern(data);
    reject([&]{cache.acquirePrepared(payload,request());});
    require(payload->read()==data&&r.allocator().statistics().liveImages==0&&cache.statistics().uniqueTextures==0,"Failed prepared upload preserves source and retires partial GPU ownership");
}

int main() {
    int failed=0;
    for(const auto& test:std::vector<std::pair<const char*,std::function<void()>>>{
            {"shared multi-resource texture",shared_resources},{"complete key isolation",isolated_keys},
            {"content hash collision",hash_collision},{"invalid input recovery",invalid_inputs},
            {"authored mip bytes",authored_mips},{"partial upload recovery",failed_upload},
            {"transferred input ownership",transferred_inputs},{"complete word and tail identity",complete_content_identity},
            {"sealed bindings and reopen",sealed_bindings},{"empty sealed lifecycle",sealed_empty_cache},{"compact linear channels",compact_linear_channels},{"complete mip qualification",compact_mip_qualification},{"packed failure ownership",compact_failure_ownership},{"immutable roundtrip",immutable_payload_roundtrip},{"immutable collision",immutable_payload_collision},{"prepared identity",prepared_cache_identity},{"prepared failure",prepared_cache_failure}}) {
        try {test.second();std::cout<<"PASS "<<test.first<<'\n';}
        catch(const std::exception& e) {++failed;std::cerr<<"FAIL "<<test.first<<": "<<e.what()<<'\n';}
    }
    std::cout<<17-failed<<"/17 sampled texture cache cases passed\n";return failed?1:0;
}
