#pragma once

#include "render/features/volumetric_clouds/VolumetricCloudsFeature.hpp"
#include "rhi/NullRhi.hpp"

#include <algorithm>
#include <cstring>
#include <deque>
#include <set>
#include <stdexcept>

namespace azurerender::test {

inline void checkCloudQueueTransfers(RenderGraph& graph, bool usesHistory) {
    constexpr unsigned graphics = 0, compute = 2;
    std::string error;
    if (!graph.compile(error, graphics, compute)) throw std::runtime_error(error);
    if (!graph.usesComputeQueue()) throw std::runtime_error("Missing cloud compute queue");
    const auto checkImage = [&](const char* name) {
        for (const auto& barrier : graph.barriers()) {
            const auto& resource = graph.resources()[barrier.resource];
            const auto& transfer = barrier.image.ownership;
            if (resource.name == name && resource.restoreImportLayout &&
                transfer.source == graphics && transfer.destination == compute) return;
        }
        throw std::runtime_error(std::string("Missing cloud image ownership transfer: ") + name);
    };
    checkImage("clouds.ground-shadow");
    checkImage("clouds.quarter-scattering");
    checkImage("clouds.quarter-distance");
    if (usesHistory) checkImage("clouds.fresh-radiance");
    rhi::NullCommandRecorder graphicsCommands, computeCommands;
    graph.execute(&graphicsCommands, {}, false, {}, [&](RenderGraphQueue queue) -> rhi::ICommandRecorder& {
        return queue == RenderGraphQueue::Graphics ? graphicsCommands : computeCommands;
    });
}

class CloudUploadProbe final : public rhi::IGpuAllocator {
public:
    std::vector<VkBuffer> uploads;
    std::vector<float> backgroundFlags;

    rhi::GpuBuffer createBuffer(VkDeviceSize bytes, VkBufferUsageFlags usage, bool host) override {
        return storage_.createBuffer(bytes, usage, host);
    }
    void destroyBuffer(rhi::GpuBuffer& buffer) noexcept override { storage_.destroyBuffer(buffer); }
    rhi::GpuImage createImage(const VkImageCreateInfo& info, bool host) override {
        return storage_.createImage(info, host);
    }
    rhi::GpuImage createImage2D(std::uint32_t width, std::uint32_t height, VkFormat format,
                               VkImageUsageFlags usage, std::uint32_t levels, bool host) override {
        return storage_.createImage2D(width, height, format, usage, levels, host);
    }
    void destroyImage(rhi::GpuImage& image) noexcept override { storage_.destroyImage(image); }
    void flush(const rhi::GpuBuffer& buffer, VkDeviceSize offset, VkDeviceSize size) override {
        uploads.push_back(buffer.buffer);
        // CloudFrame std430 layout: three matrices and nine vec4s precede shadow.
        constexpr auto flagOffset = (3 * 16 + 9 * 4 + 1) * sizeof(float);
        if (!buffer.mapped || offset || size < flagOffset + sizeof(float))
            throw std::runtime_error("Truncated cloud parameter upload");
        float flag{};
        std::memcpy(&flag, static_cast<const char*>(buffer.mapped) + flagOffset, sizeof(float));
        backgroundFlags.push_back(flag);
        storage_.flush(buffer, offset, size);
    }
    void invalidate(const rhi::GpuBuffer& buffer, VkDeviceSize offset, VkDeviceSize size) override {
        storage_.invalidate(buffer, offset, size);
    }
    const rhi::GpuAllocatorStatistics& statistics() const noexcept override { return storage_.statistics(); }

private:
    rhi::NullGpuAllocator storage_;
};

inline void checkCloudFrames(const char* shaders, unsigned slots) {
    rhi::NullRhi backend;
    CloudUploadProbe allocator;
    RenderContext context;
    context.rhi = &backend;
    context.allocator = &allocator;
    context.maxFramesInFlight = slots;
    context.shaderDirectory = shaders;
    context.renderExtent = {64, 48};
    context.sceneColorFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    std::unique_ptr<FeatureTexture> color, depth;
    using namespace textureUse;
    FeatureTextureBatch targets(backend);
    targets.add(color, VK_IMAGE_VIEW_TYPE_2D, {64, 48, 1}, context.sceneColorFormat, 1, 1,
                {colorLoad | colorWrite, fragmentRead});
    targets.add(depth, VK_IMAGE_VIEW_TYPE_2D, {64, 48, 1}, VK_FORMAT_R32_SFLOAT, 1, 1,
                {fragmentRead, computeRead | fragmentRead});
    targets.commit();
    VolumetricCloudsFeature feature;
    feature.attach(context);
    const auto bufferBindings = [&]() {
        return std::count_if(backend.calls.begin(), backend.calls.end(),
                             [](const auto& call) { return call.name == "writeDescriptorBuffer"; });
    };
    if (bufferBindings() != 4 * slots) throw std::runtime_error("Expected four cloud buffer bindings per slot");

    struct Pending {
        std::set<VkImage> history;
        std::set<VkBuffer> parameters;
    };
    std::deque<Pending> pending;
    VkImage submitted = VK_NULL_HANDLE;
    unsigned slot = 0;
    for (unsigned i = 0; i < 3 * slots + 4; ++i) {
        const bool abandon = i == slots;
        if (pending.size() == slots) pending.pop_front();
        if (i == 2 * slots + 2) {
            pending.clear();
            feature.resize(context);
            submitted = VK_NULL_HANDLE;
        }
        context.currentFrame = slot;
        SceneFrameData frame;
        frame.timeSeconds = i / 60.;
        feature.prepare(frame);
        allocator.uploads.clear();
        allocator.backgroundFlags.clear();
        backend.calls.clear();
        RenderGraph graph;
        RenderGraphBlackboard board;
        SceneGraphResources scene{};
        scene.color = color->import(graph, "color").resource;
        scene.depth = depth->import(graph, "depth").resource;
        for (auto stage : {RenderFeatureStage::ComputePrepass, RenderFeatureStage::OpaqueScene,
                           RenderFeatureStage::Volumetric}) {
            feature.declareStagePasses(stage, graph, scene, context, board);
            if (stage == RenderFeatureStage::ComputePrepass && i % 3 != 0)
                board.publish(requestCloudBackground, i % 3 == 1);
        }
        if (allocator.backgroundFlags != std::vector<float>{0.F, i % 3 == 1 ? 1.F : 0.F})
            throw std::runtime_error("Cloud integration lost or retained a secondary sky request");
        if (bufferBindings()) throw std::runtime_error("Cloud parameter descriptor rewritten during frame");
        graph.markOutput(scene.color);
        checkCloudQueueTransfers(graph, submitted != VK_NULL_HANDLE);

        Pending current;
        for (auto buffer : allocator.uploads) {
            if (!current.parameters.insert(buffer).second)
                throw std::runtime_error("Cloud parameter buffer flushed twice in one frame");
            for (const auto& older : pending)
                if (older.parameters.count(buffer)) throw std::runtime_error("Cloud upload still in flight");
        }
        if (current.parameters.size() != 2)
            throw std::runtime_error("Expected independent shadow and integration uploads");
        for (const auto& pass : graph.passes()) {
            const bool shadow = pass.name == "clouds.ground-shadow";
            if (!shadow && pass.name != "clouds.quarter-trace" && pass.name != "clouds.ray-march"
                        && pass.name != "clouds.temporal-resolve") continue;
            const auto expected = allocator.uploads[shadow ? 0 : 1];
            if (std::none_of(pass.uses.begin(), pass.uses.end(), [&](const RenderGraphUse& use) {
                    return !use.write && graph.buffer(use.resource) == expected;
                }))
                throw std::runtime_error("Cloud pass reads the wrong parameter buffer");
        }
        auto image = [&](const char* name) {
            for (const auto& resource : graph.resources())
                if (resource.name == name) return resource.initial.image;
            throw std::runtime_error("Missing cloud history image");
        };
        const auto prior = image("clouds.prior-color");
        const auto next = image("clouds.color");
        const auto distance = image("clouds.distance");
        if (submitted && prior != submitted) throw std::runtime_error("Abandoned cloud history reused");
        current.history = {prior, next, image("clouds.prior-distance"), distance};
        if (current.history.size() != 4) throw std::runtime_error("Cloud history aliases its input");
        for (const auto& older : pending)
            if (older.history.count(next) || older.history.count(distance))
                throw std::runtime_error("Cloud history overwritten before its last reader retired");
        if (abandon) {
            feature.onFrameAbandoned();
        } else {
            feature.onFrameSubmitted(i + 1);
            pending.push_back(current);
            submitted = next;
            slot = (slot + 1) % slots;
        }
    }
    feature.detach(context);
    if (allocator.statistics().liveBuffers) throw std::runtime_error("Cloud parameters leaked");
}

} // namespace azurerender::test
