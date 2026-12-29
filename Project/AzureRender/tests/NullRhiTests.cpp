#include "support/Check.hpp"
#include "rhi/NullRhi.hpp"
#include "rhi/DescriptorSetCache.hpp"
#include "rhi/ScopedShaderModule.hpp"

#include <cstring>
#include <cstdio>
#include <string>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace {

using azurerender::rhi::NullCommandRecorder;
using azurerender::rhi::NullGpuAllocator;
using azurerender::rhi::NullRhi;
using azurerender::rhi::RecordedCall;
using azurerender::rhi::RenderPassBeginDesc;

std::size_t countCalls(
    const std::vector<RecordedCall>& calls,
    const std::string& name) {
    std::size_t count = 0;
    for (const RecordedCall& call : calls) {
        if (call.name == name) {
            ++count;
        }
    }
    return count;
}

}  // namespace

int main() try {
    {
        NullRhi backend;
        NullCommandRecorder commands;
        const auto single = backend.createDescriptorSetLayout({});
        const VkDescriptorSetLayout slots[] = {single, single, single};
        const auto layout = backend.createPipelineLayoutForSets(slots, 3, nullptr);
        AZURE_TEST_CHECK(backend.calls.back().detail.find("sets=3") != std::string::npos);
        azurerender::rhi::DescriptorPoolDesc capacity{};
        capacity.maxSets = 5;
        const auto pool = backend.createDescriptorPool(capacity);
        auto sets = backend.allocateDescriptorSets(pool, single, 5);
        azurerender::rhi::DescriptorSetCache cache;
        AZURE_TEST_CHECK(cache.changed(layout, sets.data(), 3));
        AZURE_TEST_CHECK(!cache.changed(layout, sets.data(), 3));
        const auto other = backend.createPipelineLayoutForSets(slots, 3, nullptr);
        AZURE_TEST_CHECK(cache.changed(other, sets.data(), 3));
        AZURE_TEST_CHECK(cache.changed(layout, sets.data(), 3));
        backend.destroyPipelineLayout(other);
        commands.bindGraphicsDescriptorSets(layout, sets.data(), 3);
        for (auto i : {0, 1, 2}) {
            std::swap(sets[i], sets[3]);
            AZURE_TEST_CHECK(cache.changed(layout, sets.data(), 3));
            commands.bindGraphicsDescriptorSets(layout, sets.data(), 3);
            AZURE_TEST_CHECK(commands.calls.at(i).detail != commands.calls.at(i + 1).detail);
        }
        AZURE_TEST_CHECK(cache.changed(layout, sets.data(), 1));
        AZURE_TEST_CHECK(cache.changed(layout, sets.data(), 3));
        AZURE_TEST_CHECK(cache.changed(layout, sets.data(), 5));
        AZURE_TEST_CHECK(cache.changed(layout, sets.data(), 3));
        cache.clear();
        AZURE_TEST_CHECK(cache.changed(layout, sets.data(), 3));
        commands.bindComputeDescriptorSets(layout, sets.data(), 3);
        AZURE_TEST_CHECK(commands.calls.back().name == "bindComputeDescriptorSet");
        AZURE_TEST_CHECK(commands.calls.at(3).detail == commands.calls.back().detail);
        sets[1] = VK_NULL_HANDLE;
        bool rejected = false;
        try { commands.bindGraphicsDescriptorSets(layout, sets.data(), 3); }
        catch (const std::invalid_argument&) { rejected = true; }
        AZURE_TEST_CHECK(rejected && commands.calls.size() == 5);
        const auto requireInvalid = [](const auto& attempt) {
            bool failed = false;
            try { attempt(); }
            catch (const std::invalid_argument&) { failed = true; }
            AZURE_TEST_CHECK(failed);
        };
        requireInvalid([&] { commands.bindComputeDescriptorSets(layout, sets.data(), 3); });
        requireInvalid([&] { commands.bindGraphicsDescriptorSets(layout, nullptr, 0); });
        requireInvalid([&] { backend.createPipelineLayoutForSets(nullptr, 3, nullptr); });
        const VkDescriptorSetLayout incomplete[]{single, VK_NULL_HANDLE, single};
        requireInvalid([&] { backend.createPipelineLayoutForSets(incomplete, 3, nullptr); });
        AZURE_TEST_CHECK(commands.calls.size() == 5);
        backend.destroyDescriptorPool(pool);
        backend.destroyPipelineLayout(layout);
        backend.destroyDescriptorSetLayout(single);
    }
    {
        NullCommandRecorder commands;
        RenderPassBeginDesc pass{};
        pass.extent = {853, 479};
        commands.beginFullExtentPass(pass);
        const auto& calls = commands.calls;
        AZURE_TEST_CHECK(calls.size() == 3 && calls[0].name == "beginRenderPass");
        AZURE_TEST_CHECK(calls[1].name == "setViewport" &&
                         calls[1].detail == "853.000000x479.000000@0.000000,0.000000");
        AZURE_TEST_CHECK(calls[2].name == "setScissor" && calls[2].detail == "853x479@0,0");
        commands.endRenderPass();
        commands.copyColorImage(reinterpret_cast<VkImage>(std::uintptr_t{5}),
                                reinterpret_cast<VkImage>(std::uintptr_t{6}), pass.extent);
        AZURE_TEST_CHECK(calls.back().name == "copyColorImage" &&
                         calls.back().detail.find("853x479") != std::string::npos);
    }
    {
        using azurerender::rhi::ScopedShaderModule;
        static_assert(!std::is_copy_constructible_v<ScopedShaderModule>);
        static_assert(std::is_nothrow_move_constructible_v<ScopedShaderModule>);
        NullRhi backend;
        {
            ScopedShaderModule original(backend, {});
            const auto handle = original.get();
            ScopedShaderModule owner(std::move(original));
            AZURE_TEST_CHECK(!original.get() && owner.get() == handle);
            AZURE_TEST_CHECK(countCalls(backend.calls, "destroyShaderModule") == 0);
        }
        AZURE_TEST_CHECK(countCalls(backend.calls, "destroyShaderModule") == 1);
        AZURE_TEST_CHECK(backend.calls.front().detail == backend.calls.back().detail);
    }
    {
        NullRhi backend;
        AZURE_TEST_CHECK(backend.supportsStorageImage(VK_FORMAT_R32_SFLOAT));
        AZURE_TEST_CHECK(backend.supportsStorageImage(VK_FORMAT_B10G11R11_UFLOAT_PACK32));
        backend.unavailableStorageFormats.insert(VK_FORMAT_B10G11R11_UFLOAT_PACK32);
        AZURE_TEST_CHECK(!backend.supportsStorageImage(VK_FORMAT_B10G11R11_UFLOAT_PACK32));
        AZURE_TEST_CHECK(backend.supportsSampledImage(VK_FORMAT_B10G11R11_UFLOAT_PACK32,true));
        AZURE_TEST_CHECK(!backend.supportsStorageImage(VK_FORMAT_UNDEFINED));
    }
    {
        using namespace azurerender::rhi;
        NullRhi backend;GraphicsPipelineDesc desc;
        desc.vertexBindings={{0,12,VK_VERTEX_INPUT_RATE_VERTEX},{1,0,VK_VERTEX_INPUT_RATE_VERTEX}};
        desc.vertexAttributes={{0,VK_FORMAT_R32G32B32_SFLOAT,0,0},{1,VK_FORMAT_R32G32B32A32_SFLOAT,0,1}};
        const auto pipeline=backend.createGraphicsPipeline(desc);
        if(backend.calls.back().detail.find(" vertexBindings=0:12:0/1:0:0/")==std::string::npos) {
            std::fprintf(stderr,"Explicit vertex streams must reach the backend\n");return 70;
        }
        backend.destroyPipeline(pipeline);
        const auto rejected=[&](const GraphicsPipelineDesc& invalid){
            const auto count=backend.calls.size();bool failed=false;
            try{backend.createGraphicsPipeline(invalid);}catch(const std::invalid_argument&){failed=true;}
            return failed&&backend.calls.size()==count;
        };
        auto invalid=desc;invalid.vertexBindings[1].binding=0;if(!rejected(invalid))return 71;
        invalid=desc;invalid.vertexAttributes[1].binding=2;if(!rejected(invalid))return 72;
        invalid=desc;invalid.vertexAttributes[1].location=0;if(!rejected(invalid))return 73;
        invalid=desc;invalid.vertexStride=12;if(!rejected(invalid))return 74;
        invalid=desc;invalid.vertexBindings[1].inputRate=static_cast<VkVertexInputRate>(123);if(!rejected(invalid))return 75;
        invalid=desc;invalid.vertexAttributes[1].format=VK_FORMAT_UNDEFINED;if(!rejected(invalid))return 76;
        NullCommandRecorder commands;
        try{commands.bindVertexStream(1,reinterpret_cast<VkBuffer>(17),32);}
        catch(const std::exception&){std::fprintf(stderr,"Additional vertex stream binding must be supported\n");return 77;}
        if(commands.calls.back().name!="bindVertexStream"||commands.calls.back().detail.find("binding=1")==std::string::npos)return 78;
        commands.bindVertexBuffer(reinterpret_cast<VkBuffer>(19),0);
        if(commands.calls.back().name!="bindVertexBuffer")return 79;
    }
    {
        using namespace azurerender::rhi;
        NullRhi backend;GraphicsPipelineDesc graphics;
        graphics.vertexSpecialization={{0,0x3f000000U}};
        graphics.fragmentSpecialization={{0,1},{7,0xffffffffU}};
        auto pipeline=backend.createGraphicsPipeline(graphics);
        if(backend.calls.back().detail.find(" fragmentSpec=0:1/7:4294967295/")==std::string::npos)return 30;
        backend.destroyPipeline(pipeline);
        graphics.fragmentSpecialization.push_back({7,0});
        const auto count=backend.calls.size();bool rejected=false;
        try{backend.createGraphicsPipeline(graphics);}catch(const std::invalid_argument&){rejected=true;}
        if(!rejected||backend.calls.size()!=count)return 31;
        graphics.fragmentSpecialization.clear();graphics.vertexSpecialization.clear();
        for(unsigned i=0;i<17;++i)graphics.vertexSpecialization.push_back({i,i+1});
        rejected=false;try{backend.createGraphicsPipeline(graphics);}catch(const std::invalid_argument&){rejected=true;}
        if(!rejected||backend.calls.size()!=count)return 32;
        ComputePipelineDesc compute{reinterpret_cast<VkShaderModule>(1),reinterpret_cast<VkPipelineLayout>(2)};
        for(unsigned i=0;i<16;++i)compute.specialization.push_back({i,i+5});
        pipeline=backend.createComputePipeline(compute);
        if(backend.calls.back().detail.find(" spec=0:5/1:6/")==std::string::npos)return 33;
        backend.destroyPipeline(pipeline);
        compute.specialization[15].id=0;rejected=false;
        try{backend.createComputePipeline(compute);}catch(const std::invalid_argument&){rejected=true;}
        if(!rejected)return 34;
        compute.specialization.clear();pipeline=backend.createComputePipeline(compute);
        if(backend.calls.back().detail.find(" spec=")!=std::string::npos)return 35;
        backend.destroyPipeline(pipeline);
    }
    {
        NullRhi backend;azurerender::rhi::GraphicsPipelineDesc desc;
        desc.depthBiasExact=true;bool rejected=false;
        try{backend.createGraphicsPipeline(desc);}catch(const std::invalid_argument&){rejected=true;}
        if(!rejected||!backend.calls.empty())return 20;
        desc.depthBias=true;backend.exactDepthBiasSupported=false;rejected=false;
        try{backend.createGraphicsPipeline(desc);}catch(const std::runtime_error&){rejected=true;}
        if(!rejected||!backend.calls.empty())return 21;
        desc.depthBiasExact=false;auto pipeline=backend.createGraphicsPipeline(desc);backend.destroyPipeline(pipeline);
        backend.exactDepthBiasSupported=true;desc.depthBiasExact=true;
        pipeline=backend.createGraphicsPipeline(desc);
        if(backend.calls.back().detail.find("exactDepthBias=1")==std::string::npos)return 22;
        backend.destroyPipeline(pipeline);
    }
    // Recording order is the contract: a pass test reads the sequence.
    NullCommandRecorder recorder;
    azurerender::rhi::ImageBarrierDesc invalid{};
    invalid.srcStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
    bool barrierRejected = false;
    try { recorder.imageBarrier(invalid); }
    catch (const std::invalid_argument&) { barrierRejected = true; }
    if (!barrierRejected || !recorder.calls.empty()) return 10;
    RenderPassBeginDesc begin{};
    begin.extent = {1280, 720};
    recorder.beginRenderPass(begin);
    recorder.bindPipeline(nullptr);
    recorder.bindDescriptorSet(nullptr, nullptr);
    recorder.drawIndexed(36, 0);
    recorder.dispatch(8, 4, 1);
    recorder.endRenderPass();
    recorder.bufferBarrier({
        VK_NULL_HANDLE,
        16,
        64,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_VERTEX_INPUT_BIT,
        VK_ACCESS_TRANSFER_WRITE_BIT,
        VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT});

    AZURE_TEST_CHECK(recorder.calls.size() == 7);
    AZURE_TEST_CHECK(recorder.calls[0].name == "beginRenderPass");
    AZURE_TEST_CHECK(recorder.calls[0].detail.find("1280x720") != std::string::npos);
    AZURE_TEST_CHECK(recorder.calls[1].name == "bindPipeline");
    AZURE_TEST_CHECK(recorder.calls[2].name == "bindDescriptorSet");
    AZURE_TEST_CHECK(recorder.calls[3].name == "drawIndexed");
    AZURE_TEST_CHECK(recorder.calls[4].name == "dispatch");
    AZURE_TEST_CHECK(recorder.calls[5].name == "endRenderPass");
    AZURE_TEST_CHECK(recorder.calls[6].name == "bufferBarrier");
    if (recorder.calls[6].detail.find("offset=16 size=64") == std::string::npos
        || recorder.calls[6].detail.find("dstAccess=4") == std::string::npos)
        return 11;
    azurerender::rhi::ImageBarrierDesc depth{};
    depth.oldLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    depth.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    depth.srcStageMask = VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    depth.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    depth.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    depth.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    depth.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    depth.baseMipLevel = 2;
    depth.mipLevels = 3;
    recorder.imageBarrier(depth);
    if (recorder.calls.back().detail.find("aspect=2 baseMip=2 mipLevels=3")
        == std::string::npos) return 12;

    // The fake allocator keeps mapped writes working and tracks statistics.
    NullGpuAllocator allocator;
    auto buffer = allocator.createBuffer(256, 0, true);
    AZURE_TEST_CHECK(buffer.buffer != VK_NULL_HANDLE);
    AZURE_TEST_CHECK(buffer.mapped != nullptr);
    std::memset(buffer.mapped, 0xAB, 256);
    AZURE_TEST_CHECK(static_cast<unsigned char*>(buffer.mapped)[255] == 0xAB);
    AZURE_TEST_CHECK(allocator.statistics().liveBuffers == 1);
    AZURE_TEST_CHECK(allocator.statistics().liveBufferBytes == 256);
    bool flushed = false;
    allocator.onFlush = [&](const auto& resource, VkDeviceSize start, VkDeviceSize length) {
        flushed = resource.buffer == buffer.buffer && start == 16 && length == 32 &&
                  static_cast<const unsigned char*>(resource.mapped)[start] == 0xAB;
    };
    allocator.flush(buffer, 16, 32);
    AZURE_TEST_CHECK(flushed);
    allocator.onFlush = {};
    allocator.destroyBuffer(buffer);
    AZURE_TEST_CHECK(buffer.buffer == VK_NULL_HANDLE);
    AZURE_TEST_CHECK(allocator.statistics().liveBuffers == 0);
    AZURE_TEST_CHECK(allocator.statistics().liveBufferBytes == 0);

    auto image = allocator.createImage2D(
        64, 64, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT);
    AZURE_TEST_CHECK(image.image != VK_NULL_HANDLE);
    AZURE_TEST_CHECK(allocator.statistics().liveImageBytes == 16384);
    allocator.destroyImage(image);
    AZURE_TEST_CHECK(allocator.statistics().liveImages == 0);
    AZURE_TEST_CHECK(allocator.statistics().liveImageBytes == 0);
    VkImageCreateInfo cubeInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    cubeInfo.imageType=VK_IMAGE_TYPE_2D;cubeInfo.extent={2,2,1};
    cubeInfo.mipLevels=1;cubeInfo.arrayLayers=6;cubeInfo.flags=VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    cubeInfo.format=VK_FORMAT_R8G8B8A8_UNORM;cubeInfo.usage=VK_IMAGE_USAGE_SAMPLED_BIT;
    auto cube=allocator.createImage(cubeInfo,false);
    if(allocator.statistics().liveImageBytes!=96){std::fprintf(stderr,"Cube allocations must retain all six layers\n");return 91;}
    allocator.destroyImage(cube);
    if(allocator.statistics().liveImageBytes!=0){std::fprintf(stderr,"Cube allocation must release every layer\n");return 92;}

    // The device mock mints distinct handles and logs creation.
    NullRhi rhi;
    {
        auto info=cubeInfo;info.imageType=VK_IMAGE_TYPE_3D;info.extent={2,3,4};
        info.arrayLayers=1;info.flags=0;
        auto volume=allocator.createImage(info,false);
        if(volume.depth!=4||allocator.statistics().liveImageBytes!=96)return 101;
        auto upload=allocator.createBuffer(96,VK_BUFFER_USAGE_TRANSFER_SRC_BIT,true);
        std::memset(upload.mapped,0x6b,96);rhi.collectImageUploads=true;
        rhi.copyBufferToImage(upload,volume,2,3);
        const auto& recorded=rhi.imageUploads.back();
        if(recorded.depth!=4||recorded.pixels.size()!=96||recorded.pixels.back()!=0x6b)return 102;
        rhi.imageUploads.clear();rhi.collectImageUploads=false;
        allocator.destroyBuffer(upload);allocator.destroyImage(volume);
        if(allocator.statistics().liveImageBytes||allocator.statistics().liveBufferBytes)return 103;
    }
    {
        azurerender::rhi::GraphicsPipelineDesc selective;
        selective.colorAttachmentCount=2;
        selective.colorWriteMasks={0,VK_COLOR_COMPONENT_R_BIT};
        if(azurerender::rhi::graphicsColorWriteMask(selective,0)!=0
            ||azurerender::rhi::graphicsColorWriteMask(selective,1)!=VK_COLOR_COMPONENT_R_BIT)return 93;
        selective.colorWriteMasks={0};
        bool rejected=false;
        try {rhi.createGraphicsPipeline(selective);}catch(const std::invalid_argument&){rejected=true;}
        if(!rejected||countCalls(rhi.calls,"createGraphicsPipeline")!=0)return 94;
        selective.colorWriteMasks={0,0x10};rejected=false;
        try {rhi.createGraphicsPipeline(selective);}catch(const std::invalid_argument&){rejected=true;}
        if(!rejected||countCalls(rhi.calls,"createGraphicsPipeline")!=0)return 95;
    }
    {
        azurerender::rhi::NullRhi dynamic;
        azurerender::rhi::GraphicsPipelineDesc desc;
        desc.dynamicAttachments.emplace();
        desc.dynamicAttachments->colorFormats = {VK_FORMAT_R8G8B8A8_UNORM};
        desc.dynamicAttachments->depthFormat = VK_FORMAT_D32_SFLOAT;
        desc.colorAttachmentCount = 1;
        auto rejected = [&] {
            try { dynamic.createGraphicsPipeline(desc); }
            catch (const std::exception&) { return true; }
            return false;
        };
        if (!rejected()) return 101;
        dynamic.dynamicRenderingSupported = true;
        const auto handle = dynamic.createGraphicsPipeline(desc);
        if (!handle) return 102;
        dynamic.destroyPipeline(handle);
        desc.colorAttachmentCount = 2;
        if (!rejected()) return 103;
        desc.colorAttachmentCount = 1;
        desc.renderPass = reinterpret_cast<VkRenderPass>(1);
        if (!rejected()) return 104;
        desc.renderPass = VK_NULL_HANDLE;
        desc.dynamicAttachments->stencilFormat = VK_FORMAT_S8_UINT;
        if (!rejected()) return 105;
    }
    const VkPipeline first =
        rhi.createGraphicsPipeline(azurerender::rhi::GraphicsPipelineDesc{});
    const VkPipeline second =
        rhi.createGraphicsPipeline(azurerender::rhi::GraphicsPipelineDesc{});
    AZURE_TEST_CHECK(first != second);
    AZURE_TEST_CHECK(countCalls(rhi.calls, "createGraphicsPipeline") == 2);
    rhi.destroyPipeline(first);
    AZURE_TEST_CHECK(countCalls(rhi.calls, "destroyPipeline") == 1);
    const auto compute = rhi.createComputePipeline({reinterpret_cast<VkShaderModule>(1), reinterpret_cast<VkPipelineLayout>(2)});
    if (!compute) return 20;
    NullCommandRecorder computeCommands;
    computeCommands.bindComputePipeline(compute);
    computeCommands.bindComputeDescriptorSet(reinterpret_cast<VkPipelineLayout>(2), reinterpret_cast<VkDescriptorSet>(3));
    computeCommands.dispatch(8,4,1);
    if (computeCommands.calls.size()!=3 || computeCommands.calls[0].name!="bindComputePipeline"
        || computeCommands.calls[1].name!="bindComputeDescriptorSet") return 21;
    bool dispatchRejected = false;
    try { computeCommands.dispatch(0, 1, 1); }
    catch (const std::invalid_argument&) { dispatchRejected = true; }
    if (!dispatchRejected || computeCommands.calls.size() != 3) return 22;
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}
