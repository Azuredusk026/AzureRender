#include "render/scene_passes/SceneDescriptorCapacity.hpp"
#include "render/scene_passes/SceneDescriptorWriter.hpp"
#include "render/ViewFogGpu.hpp"
#include "render/FogVolumeData.hpp"
#include "render/IrradianceClipmapGpu.hpp"
#include "../support/IrradianceClipmapFixture.hpp"
#include "rhi/NullRhi.hpp"

#include <algorithm>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <type_traits>

using namespace azurerender;
namespace {
using Bindings = SceneDescriptorBindings;

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

template<class Error, class F> void reject(F operation) {
    try { operation(); } catch (const Error&) { return; }
    throw std::runtime_error("Unexpected success");
}

class Probe final : public rhi::IRhi {
public:
    rhi::NullRhi backend;
    std::vector<VkDescriptorPool> pools, released;
    std::vector<VkDescriptorSetLayout> layouts, destroyed;
    bool wrongOrder = false;

    VkDescriptorSetLayout createDescriptorSetLayout(const std::vector<rhi::DescriptorBindingDesc>& desc) override {
        layouts.push_back(backend.createDescriptorSetLayout(desc));
        return layouts.back();
    }
    void destroyDescriptorSetLayout(VkDescriptorSetLayout handle) override {
        wrongOrder |= pools != released;
        destroyed.push_back(handle);
        backend.destroyDescriptorSetLayout(handle);
    }
    VkDescriptorPool createDescriptorPool(const rhi::DescriptorPoolDesc& desc) override {
        pools.push_back(backend.createDescriptorPool(desc));
        return pools.back();
    }
    void destroyDescriptorPool(VkDescriptorPool handle) override {
        released.push_back(handle);
        backend.destroyDescriptorPool(handle);
    }
    std::vector<VkDescriptorSet> allocateDescriptorSets(VkDescriptorPool pool, VkDescriptorSetLayout layout,
                                                         unsigned count) override {
            auto sets = backend.allocateDescriptorSets(pool, layout, count);
                return sets;
    }
    rhi::IGpuAllocator& allocator() override { return backend.allocator(); }
    bool supportsSampledImage(VkFormat f,bool linear)const override {return backend.supportsSampledImage(f,linear);}
    void copyBuffer(const rhi::GpuBuffer& a,const rhi::GpuBuffer& b,VkDeviceSize s)override {backend.copyBuffer(a,b,s);}
    void transitionImageLayout(const rhi::GpuImage& a,VkImageLayout b,VkImageLayout c,unsigned d)override {backend.transitionImageLayout(a,b,c,d);}
    void copyBufferToImage(const rhi::GpuBuffer& a,const rhi::GpuImage& b,unsigned w,unsigned h,unsigned l,unsigned bytes)override {backend.copyBufferToImage(a,b,w,h,l,bytes);}
    void clearImage(const rhi::GpuImage& image)override {backend.clearImage(image);}
    void generateMipmaps(const rhi::GpuImage& i,VkFormat f,unsigned w,unsigned h,unsigned l)override {backend.generateMipmaps(i,f,w,h,l);}
    VkImageView createImageView(VkImage i,VkFormat f,VkImageAspectFlags a,unsigned l,unsigned b=0,VkImageViewType t=VK_IMAGE_VIEW_TYPE_2D,unsigned layers=1)override {return backend.createImageView(i,f,a,l,b,t,layers);}
    void destroyImageView(VkImageView value)override {backend.destroyImageView(value);}
    VkSampler createSampler(const rhi::SamplerDesc& desc)override {return backend.createSampler(desc);}
    void destroySampler(VkSampler value)override {backend.destroySampler(value);}
    void executeOneShot(const std::function<void(rhi::ICommandRecorder&)>& record)override {backend.executeOneShot(record);}
#define UNUSED_RHI_RESULT(type,name,args) type name args override {throw std::logic_error("Unexpected RHI operation: " #name);}
#define UNUSED_RHI_VOID(name,args) void name args override {throw std::logic_error("Unexpected RHI operation: " #name);}
    UNUSED_RHI_RESULT(VkShaderModule,createShaderModule,(const std::vector<char>&))
    UNUSED_RHI_VOID(destroyShaderModule,(VkShaderModule))
    UNUSED_RHI_RESULT(VkPipelineLayout,createPipelineLayout,(VkDescriptorSetLayout,const rhi::PushConstantRangeDesc*))
    UNUSED_RHI_VOID(destroyPipelineLayout,(VkPipelineLayout))
    UNUSED_RHI_RESULT(VkPipeline,createGraphicsPipeline,(const rhi::GraphicsPipelineDesc&))
    UNUSED_RHI_VOID(destroyPipeline,(VkPipeline))
    UNUSED_RHI_RESULT(VkPipeline,createComputePipeline,(const rhi::ComputePipelineDesc&))
    struct Record {
        VkDescriptorSet set;
        unsigned id;
        VkDescriptorType type;
        VkBuffer buffer{};
        VkDeviceSize range{};
        std::vector<VkDescriptorImageInfo> images{};
    };
    std::vector<Record> writes;
    std::size_t failAt = 0;
    struct Failure {};
    void push(Record row) {
        writes.push_back(std::move(row));
        if (writes.size() == failAt) throw Failure{};
    }
    void writeDescriptorImage(const rhi::DescriptorImageWrite& v) override {
        push({v.set, v.binding, v.type, {}, {}, {{v.sampler, v.view, v.layout}}});
    }
    void writeDescriptorImageArray(const rhi::DescriptorImageArrayWrite& v) override {
        push({v.set, v.binding, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, {}, {}, v.elements});
    }
    void writeDescriptorBuffer(const rhi::DescriptorBufferWrite& v) override {
        push({v.set, v.binding, v.type, v.buffer, v.range});
    }
    const Record& find(VkDescriptorSet set, unsigned id) const {
        for (const auto& row : writes) if (row.set == set && row.id == id) return row;
        throw std::runtime_error("Missing write");
    }
    UNUSED_RHI_RESULT(VkRenderPass,createRenderPass,(const rhi::RenderPassDesc&))
    UNUSED_RHI_VOID(destroyRenderPass,(VkRenderPass))
    UNUSED_RHI_RESULT(VkFramebuffer,createFramebuffer,(const rhi::FramebufferDesc&))
    UNUSED_RHI_VOID(destroyFramebuffer,(VkFramebuffer))
#undef UNUSED_RHI_RESULT
#undef UNUSED_RHI_VOID
};

using Writer = SceneDescriptorWriter;
template<class T> T handle(std::uintptr_t id) { return reinterpret_cast<T>(id); }
Writer::Texture image(unsigned id) { return {handle<VkImageView>(id), handle<VkSampler>(id + 500)}; }
Writer::Buffer buffer(unsigned id) {
    Writer::Buffer b{};
    b.buffer = handle<VkBuffer>(id);
    b.size = id + 1024;
    return b;
}

void environment(Probe& gpu, const Bindings& owner, bool indexed) {
    const auto old = image(1), next = image(77);
    const auto update = [&]{ Writer::updateEnvironment(gpu, owner, indexed, old, next); };
    const auto& sets = owner.sets();
    const auto verify = [&](std::size_t at, std::size_t slot, Writer::Texture expected) {
        const auto& row = gpu.writes.at(at);
        require(row.set == sets.at(slot) && row.id == (indexed ? 1U : 4U), "Wrong environment destination");
        require(row.type == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER && row.images.size() == 1,
                "Updating world also replaced a material");
        const auto& value = row.images.front();
        require(value.imageView == expected.view && value.sampler == expected.sampler &&
                value.imageLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, "Incorrect environment map");
    };
    for (std::size_t failure = 1; failure <= sets.size(); ++failure) {
        gpu.writes.clear();
        gpu.failAt = failure;
        reject<Probe::Failure>(update);
        require(gpu.writes.size() == failure * 2, "Incomplete rollback");
        for (std::size_t i = 0; i < failure; ++i) {
            verify(i, i, next);
            verify(failure + i, failure - 1 - i, old);
        }
    }
    gpu.failAt = 0;
    gpu.writes.clear();
    update();
    require(gpu.writes.size() == sets.size(), "Missed an environment descriptor");
    for (std::size_t i = 0; i < sets.size(); ++i) verify(i, i, next);
}

void runtime(Probe& gpu, const Bindings& owner, unsigned count) {
    const auto a = buffer(1), b = buffer(2), c = buffer(3), d = buffer(4);
    const auto view = image(721).view;
    const auto resolve = handle<VkDescriptorSet>(9132);
    std::optional<bool> visible = false;
    VkImageView atlas{};
    bool published = false;
    auto verify = [&](auto write, std::initializer_list<unsigned> ids, auto invalid, bool extra = false) {
        const auto n = count * ids.size() + unsigned(extra);
        for (std::size_t f = 1; f <= n; ++f) {
            gpu.failAt = f;
            gpu.writes.clear();
            reject<Probe::Failure>(write);
            require(invalid(), "Partial slot published");
        }
        gpu.writes.clear();
        gpu.failAt = 0;
        write();
        require(gpu.writes.size() == n, "Unexpected update count");
        std::size_t index = 0;
        for (unsigned i = 0; i < count; ++i) for (unsigned id : ids) {
            const auto& row = gpu.writes.at(index++);
            require(row.set == owner.at(1, i) && row.id == id, "Cross-slot update");
        }
        if (extra) require(gpu.find(resolve, 5).images.at(0).imageView == view, "Resolve missing");
    };
    const auto uncached = [] { return true; };
    verify([&]{ Writer::updateGeometry(gpu, owner, 1, a, b, c, &d); }, {10,13,22,17}, uncached);
    require(gpu.find(owner.at(1, 0), 13).range == b.size, "Instance growth range");
    verify([&]{ Writer::updateGeometry(gpu, owner, 1, a, b, c, nullptr); }, {10,13,22}, uncached);
    verify([&]{ Writer::updateHistory(gpu, owner, 1, {a,b,c}); }, {45,46,49}, uncached);
    verify([&]{ Writer::updateOutline(gpu, owner, 1, image(20)); }, {26}, uncached);
    verify([&]{ Writer::updateAtlas(gpu, owner, 1, view, atlas); }, {29}, [&]{ return !atlas; });
    require(atlas == view, "Atlas cache");
    for (bool active : {true, false}) {
        verify([&]{ Writer::updateVisibility(gpu, owner, 1, {view, image(2).view}, active, visible); },
               {50,51}, [&]{ return !visible.has_value(); });
        require(visible == active, "Reference cache");
    }
    for (bool withResolve : {false,true}) {
        verify([&]{ Writer::publishReflection(gpu, owner, 1, view, VK_IMAGE_LAYOUT_GENERAL,
                                              withResolve ? resolve : VK_NULL_HANDLE, published); },
               {37}, [&]{ return !published; }, withResolve);
        require(published, "Reflection cache");
    }
    gpu.writes.clear();
    reject<std::out_of_range>([&]{ Writer::updateOutline(gpu, owner, 2, image(4)); });
    require(gpu.writes.empty(), "Invalid slot emitted writes");
}

std::size_t exercise(Probe& gpu, bool indexed, bool full, unsigned reserve = 0) {
    std::vector<SceneMaterialTable::Bindings> materials;
    for (unsigned n : {10U, 20U})
        materials.push_back({image(n),image(n+1),image(n+2),image(n+3),image(n+4),image(n+5),
                             image(n+6),n == 10 ? Writer::Texture{} : image(n+7),image(n+8)});
    const auto a = buffer(1), b = buffer(2), c = buffer(3), d = buffer(4);
    const std::vector<Writer::Texture> masks{image(31),image(32)};
    const Writer::Projection projection{d,masks};
    const Writer::Materials resources{materials,image(1),image(2),a,full ? &projection : nullptr};
    const Writer writer(gpu, resources, indexed, reserve);
    reject<std::invalid_argument>([&]{ Writer bad(gpu, resources, false, 3); });
    reject<std::invalid_argument>([&]{ Writer bad(gpu, resources, true, 1); });
    const std::vector<SceneMaterialTable::Bindings> empty;
    reject<std::invalid_argument>([&]{ Writer bad(gpu, {empty,image(1),image(2),a,nullptr}, indexed); });
    const Writer::History history{a,b,c};
    Writer::Surface surface;
    for (unsigned i = 0; i < 4; ++i) surface.attachments[i] = image(40 + i);
    surface.statistics = &c;
    surface.selection = &d;
    ViewFogBinding binding;
    binding.enabled = true;
    binding.asset = "assets:/field.azfog";
    binding.captureView = CameraViewDescriptor{};
    binding.projection.extent = {2560,1440};
    FogVolumeData data;
    data.dimensions = {1,1,1};
    data.rgba16f = {0,0,0,0x3c00};
    ViewFogGpu fog(gpu, binding, data, 2);
    IrradianceClipmapGpu clipmap(gpu, test::clipmapFixture());
    Bindings owner;
    SceneDescriptorLayout spec{2,materials.size(),indexed};
    spec.indexedReserve = reserve;
    spec.opaqueRadiance = !full && indexed;
    spec.objectShadows = spec.fog = spec.probeField = spec.clipmap = spec.outlineProjection = full;
    spec.shadowHistory = spec.surfaceRadiance = spec.diagnostics = spec.frameSelection = full;
    const auto plan = spec.plan();
    std::optional<VkImageView> atlas;
    if (full) atlas = indexed ? image(33).view : VkImageView{};
    const auto write = [&](const Bindings::Sets& pending) {
        require(owner.sets().empty(), "Pending sets escaped");
        for (unsigned slot : {0U,1U})
            writer.writeSlot(pending, slot, {a,b,c,d,a,96},
                {image(9), full ? &b : nullptr, full ? &clipmap : nullptr, full ? clipmap.parameters() : d,a,b,c},
                {image(3), c, atlas, {image(10).view,image(4).view},
                 full ? &history : nullptr},
                {image(5), image(6).view, image(7).view, full ? &fog : nullptr, image(slot ? 8 : 5).view},
                {spec.opaqueRadiance ? &b : nullptr, full ? &surface : nullptr});
    };
    gpu.writes.clear();
    owner.initialize(gpu, spec, write);
    const auto n = gpu.writes.size();
    require(n == (plan.bindings.size() - unsigned(full)) * plan.pool.maxSets, "Unexpected binding count");
    for (unsigned slot : {0U,1U}) for (unsigned i = 0; i < plan.setsPerSlot; ++i) {
        const auto set = owner.at(slot, i);
        for (const auto& desc : plan.bindings) {
            if (desc.binding == 44) continue;
            const auto& row = gpu.find(set, desc.binding);
            require(row.type == desc.type && (row.buffer ? 1 : row.images.size()) == desc.count, "Layout mismatch");
        }
        auto view = [&](unsigned id, unsigned offset = 0) { return gpu.find(set,id).images.at(offset).imageView; };
        require(view(26) == image(10).view && view(19) == image(6).view &&
                gpu.find(set,19).images.front().sampler == image(5).sampler, "Snapshot fallback");
        require(gpu.find(set,13).range == 96 && gpu.find(set,17).buffer == b.buffer, "Geometry binding");
        if (indexed) {
            if (reserve) {
                for (unsigned j = 20; j < 2 + reserve*9; ++j)
                    require(view(1,j) == image(10).view, "Uninitialised reserved descriptor");
                if (full) require(view(31, reserve-1) == masks.front().view, "Uninitialised projection");
            }
            require(view(1,0) == image(1).view && view(1,1) == image(2).view, "Shared texture order");
            for (unsigned m : {0U,1U}) for (unsigned j = 0; j < 9; ++j)
                require(view(1,2 + 9*m + j) == image(10 + m*10 + (m == 0 && j == 7 ? 1 : j)).view, "Texture array");
        } else {
            const unsigned ids[]{1,2,3,5,6,7,8,12,25};
            require(view(4) == image(1).view && view(11) == image(2).view, "Shared texture slots");
            for (unsigned j = 0; j < 9; ++j)
                require(view(ids[j]) == image(10 + i*10 + (i == 0 && j == 7 ? 1 : j)).view, "Fixed texture");
        }
        if (full) {
            require(view(29) == *atlas && view(51) == image(4).view, "Prepared atlas and identity fallback");
            require(view(36) == image(slot ? 8 : 5).view && view(18) == image(5).view, "Fog depth selection");
            require(view(31) == masks[i].view && view(50) == image(10).view, "Projection or visibility");
            require(gpu.find(set,45).buffer == a.buffer && gpu.find(set,46).buffer == b.buffer &&
                    gpu.find(set,49).buffer == c.buffer, "Shadow history order");
            require(view(41) == image(43).view && gpu.find(set,43).buffer == d.buffer, "Surface radiance");
        } else if (indexed) require(gpu.find(set,38).buffer == b.buffer, "Opaque radiance");
    }
    environment(gpu, owner, indexed);
    if (full) runtime(gpu, owner, plan.setsPerSlot);
    for (std::size_t f = 1; f <= n; ++f) {
        gpu.writes.clear();
        gpu.failAt = f;
        reject<Probe::Failure>([&]{ owner.rebuild(write); });
        require(owner.layout() && owner.sets().empty() && gpu.pools == gpu.released, "Failed rebuild leaked");
        owner.reset();
        gpu.writes.clear();
        reject<Probe::Failure>([&]{ owner.initialize(gpu, spec, write); });
        require(!owner.layout() && owner.sets().empty() && gpu.pools == gpu.released, "Failed initial write leaked");
        gpu.failAt = 0;
        owner.initialize(gpu, spec, write);
    }
    owner.rebuild(write);
    owner.reset();
    require(gpu.pools == gpu.released && gpu.layouts == gpu.destroyed && !gpu.wrongOrder, "Cleanup order");
    return n;
}
} // namespace

int main() try {
    using namespace azurerender;
    RenderDeviceCapabilities caps;
    caps.descriptorIndexingSupported = caps.descriptorIndexingEnabled = true;
    auto& limits = caps.limits;
    limits.maxPerStageDescriptorSampledImages = limits.maxDescriptorSetSampledImages = 64;
    limits.maxPerStageDescriptorSamplers = limits.maxDescriptorSetSamplers = 64;
    limits.maxPerStageResources = 128;
    ResourceAccessRequirements request{20, 10, 4};
    request.vertexCombinedImageSamplers = 2;
    auto select = [&](const char* s){ return indexedMaterialReserve(s, 2, caps, request); };
    require(!select(nullptr) && !select("") && !select("4 ") && !select("-2") && !select("1") &&
            !select("16385") && !select("8") && select("4") == 4, "Reserve bounds");
    limits.maxDescriptorSetSamplers = 40;
    require(!select("4"), "Vertex descriptors did not count against the set budget");
    caps.descriptorIndexingEnabled = false;
    require(!select("3"), "Fixed device received a reserve");
    Probe gpu;
    std::size_t count = 0;
    for (bool indexed : {false,true}) for (bool full : {false,true}) count += exercise(gpu,indexed,full);
    count += exercise(gpu, true, true, 4);
    count += exercise(gpu, true, false, 3);
    require(gpu.allocator().statistics().liveBuffers == 0 && gpu.allocator().statistics().liveImages == 0,
            "Borrowed resources leaked");
    std::cout << count << " initial and " << count << " rebuild write failures checked\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
