#pragma once

#include "render/features/ocean/FftOceanFeature.hpp"
#include "rhi/NullRhi.hpp"
#include <algorithm>
#include <stdexcept>
#include <vector>

namespace azurerender::test {

class OceanGridAllocator final : public rhi::IGpuAllocator {
public:
    rhi::NullGpuAllocator storage;
    VkBuffer indexBuffer = VK_NULL_HANDLE;
    unsigned uploads = 0;
    static constexpr unsigned cells = 320;
    static constexpr unsigned count = cells * cells * 6;
    static constexpr VkDeviceSize bytes = count * sizeof(std::uint32_t);

    rhi::GpuBuffer createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, bool host) override {
        if (usage & VK_BUFFER_USAGE_INDEX_BUFFER_BIT) {
            if (host || size != bytes || !(usage & VK_BUFFER_USAGE_TRANSFER_DST_BIT))
                throw std::runtime_error("Expected a static 32-bit ocean index buffer");
        }
        auto buffer = storage.createBuffer(size, usage, host);
        if (usage & VK_BUFFER_USAGE_INDEX_BUFFER_BIT) indexBuffer = buffer.buffer;
        return buffer;
    }
    void flush(const rhi::GpuBuffer& buffer, VkDeviceSize offset, VkDeviceSize size) override {
        if ((buffer.usage & VK_BUFFER_USAGE_TRANSFER_SRC_BIT) && buffer.size == bytes) {
            if (offset || size != bytes || !buffer.mapped) throw std::runtime_error("Incomplete index upload");
            checkGrid(static_cast<const std::uint32_t*>(buffer.mapped));
            ++uploads;
        }
        storage.flush(buffer, offset, size);
    }
    void destroyBuffer(rhi::GpuBuffer& buffer) noexcept override { storage.destroyBuffer(buffer); }
    rhi::GpuImage createImage(const VkImageCreateInfo& info, bool host) override {
        return storage.createImage(info, host);
    }
    rhi::GpuImage createImage2D(std::uint32_t width, std::uint32_t height, VkFormat format,
                               VkImageUsageFlags usage, std::uint32_t levels, bool host) override {
        return storage.createImage2D(width, height, format, usage, levels, host);
    }
    void destroyImage(rhi::GpuImage& image) noexcept override { storage.destroyImage(image); }
    void invalidate(const rhi::GpuBuffer& buffer, VkDeviceSize offset, VkDeviceSize size) override {
        storage.invalidate(buffer, offset, size);
    }
    const rhi::GpuAllocatorStatistics& statistics() const noexcept override { return storage.statistics(); }

private:
    static void checkGrid(const std::uint32_t* indices) {
        // Reference the six original vertex shader addresses, including both sides of every seam.
        constexpr unsigned dx[] = {0, 1, 0, 1, 1, 0};
        constexpr unsigned dy[] = {0, 0, 1, 0, 1, 1};
        constexpr unsigned stride = cells + 1;
        std::vector<bool> seen(stride * stride);
        for (unsigned vertex = 0; vertex < count; ++vertex) {
            const unsigned cell = vertex / 6;
            const auto index = indices[vertex];
            if (index >= seen.size() || index % stride != cell % cells + dx[vertex % 6] ||
                index / stride != cell / cells + dy[vertex % 6])
                throw std::runtime_error("Ocean projected grid changed triangle order or vertex address");
            seen[index] = true;
        }
        if (std::find(seen.begin(), seen.end(), false) != seen.end())
            throw std::runtime_error("Ocean projected grid skipped a vertex");
    }
};

inline void checkOceanGrid(const char* shaders) {
    rhi::NullRhi backend;
    OceanGridAllocator allocator;
    RenderContext context;
    context.rhi = &backend;
    context.allocator = &allocator;
    context.shaderDirectory = shaders;
    context.sceneColorFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    context.depthFormat = VK_FORMAT_D32_SFLOAT;
    FftOceanFeature feature(16);
    feature.attach(context);
    const auto buffer = allocator.indexBuffer;
    if (!buffer || allocator.uploads != 1) throw std::runtime_error("Missing ocean grid upload");
    for (unsigned width : {64u, 65u}) {
        context.renderExtent = {width, 48};
        feature.resize(context);
        std::unique_ptr<FeatureTexture> color, depth;
        using namespace textureUse;
        FeatureTextureBatch targets(backend);
        targets.add(color, VK_IMAGE_VIEW_TYPE_2D, {width, 48, 1}, context.sceneColorFormat, 1, 1,
                    {colorLoad | colorWrite, computeRead});
        targets.add(depth, VK_IMAGE_VIEW_TYPE_2D, {width, 48, 1}, VK_FORMAT_R32_SFLOAT, 1, 1,
                    {computeRead, computeRead | fragmentRead});
        targets.commit();
        feature.prepare({});
        RenderGraph graph;
        RenderGraphBlackboard board;
        SceneGraphResources scene{};
        scene.color = color->import(graph, "color").resource;
        scene.depth = depth->import(graph, "depth").resource;
        feature.declarePasses(graph, scene, context, board);
        feature.declareStagePasses(RenderFeatureStage::WaterSurface, graph, scene, context, board);
        const auto& passes = graph.passes();
        const auto draw = std::find_if(passes.begin(), passes.end(), [](const auto& pass) {
            return pass.name == "ocean.projected-grid";
        });
        if (draw == passes.end() || std::none_of(draw->uses.begin(), draw->uses.end(), [&](const auto& use) {
                return !use.write && use.usage == RenderGraphUsage::IndexBuffer && graph.buffer(use.resource) == buffer;
            })) throw std::runtime_error("Missing projected grid index dependency");
        rhi::NullCommandRecorder commands;
        draw->recordCommands(commands);
        const auto& calls = commands.calls;
        rhi::NullCommandRecorder expected;
        expected.bindIndexBuffer(buffer, 0);
        if (calls.size() < 2 || calls[calls.size() - 2].name != "bindIndexBuffer" ||
            calls[calls.size() - 2].detail != expected.calls.front().detail ||
            std::count_if(calls.begin(), calls.end(), [](const auto& call) {
                return call.name == "draw" || call.name == "drawIndexed";
            }) != 1 ||
            calls.back().name != "drawIndexed" || calls.back().detail != "614400 from 0 x1 @0" ||
            allocator.indexBuffer != buffer || allocator.uploads != 1)
            throw std::runtime_error("Expected one indexed ocean grid draw across resize");
        feature.onFrameAbandoned();
        feature.resize(context);
    }
    feature.detach(context);
    if (allocator.statistics().liveBuffers) throw std::runtime_error("Ocean grid buffer leaked");
    allocator.storage.allocationFailureAfter = 1;
    try {
        feature.attach(context);
        throw std::runtime_error("Ocean grid allocation failure not propagated");
    } catch (const std::bad_alloc&) {
        if (allocator.statistics().liveBuffers) throw std::runtime_error("Partial grid upload leaked");
    }
}

} // namespace azurerender::test
