#include "render/RenderViewService.hpp"
#include "scenes/CharacterSceneRenderer.hpp"
#include "../support/VulkanComputeFixture.hpp"
#include "../support/Check.hpp"

#include <algorithm>
#include <filesystem>
#include <cmath>
#include <iostream>

using namespace azurerender;

namespace {
constexpr unsigned kProfileWidth = 64, kProfileHeight = 48, kProfilePixels = kProfileWidth * kProfileHeight;
constexpr VkDeviceSize kProfileBytes = kProfilePixels * sizeof(float);

// A 90 degree lens projects the z=1 face of the [-1,1] cube to
// 48/d pixels. Near=1, far=9. Both views have integer-aligned edges,
// so every pixel, including the background, has a unique expected depth.
void checkCube(const float* actual, int distance, int centerX) {
    const float surface = 9.F / 8.F * (1.F - 1.F / distance);
    const int half = 24 / distance;
    for (int y = 0; y < static_cast<int>(kProfileHeight); ++y) {
        for (int x = 0; x < static_cast<int>(kProfileWidth); ++x) {
            const bool hit = x >= centerX - half && x < centerX + half && y >= 24 - half && y < 24 + half;
            const auto value = actual[y * kProfileWidth + x];
            const float expected = hit ? surface : 1.F;
            if (!std::isfinite(value) || std::abs(value - expected) > 2.e-6F)
                throw std::runtime_error("Incorrect depth at " + std::to_string(x) + "," + std::to_string(y) +
                                         " expected " + std::to_string(expected) + " got " + std::to_string(value));
        }
    }
}

void compare(test::VulkanComputeFixture& gpu, RenderContext& base, RenderViewService& views,
             RenderViewHandle depth, std::uint64_t serial, int distance, int centerX) {
    SceneFrameData frame;
    base.currentFrame = serial % 2;
    views.request(depth);
    RenderGraph graph;
    views.schedule(graph, frame, base, serial);
    const auto sample = views.sampleForGraph(depth, graph, serial);
    AZURE_TEST_CHECK(sample && sample->view && sample->layout == VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    const auto input = sample->resource;
    AZURE_TEST_CHECK(graph.resources().at(input).initial.aspectMask == VK_IMAGE_ASPECT_DEPTH_BIT);
    const auto passCount = [&](const char* name) {
        return std::count_if(graph.passes().begin(), graph.passes().end(),
                             [&](const auto& p) { return p.name == name; });
    };
    AZURE_TEST_CHECK(passCount("mesh-depth-only") == 1 && passCount("character-main") == 0);
    AZURE_TEST_CHECK(passCount("character-opaque-depth") == 0);
    auto buffer = gpu.allocator.createBuffer(kProfileBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true);
    try {
        const auto copy = graph.addCommandPass("read-profile-depth", [&](rhi::ICommandRecorder& commands) {
            commands.copyDepthImageToBuffer(graph.image(input), buffer.buffer, {kProfileWidth, kProfileHeight});
            rhi::BufferBarrierDesc host{};
            host.buffer = buffer.buffer;
            host.size = kProfileBytes;
            host.srcStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
            host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            host.dstStageMask = VK_PIPELINE_STAGE_HOST_BIT;
            host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
            commands.bufferBarrier(host);
        });
        graph.use(copy, input, RenderGraphUsage::TransferSrc, false);
        const auto ready = graph.addPass("restore-profile-depth");
        graph.dependsOn(ready, copy);
        graph.use(ready, input, RenderGraphUsage::Sampled, false);
        std::string error;
        if (!graph.compile(error)) throw std::runtime_error(error);
        gpu.submit([&](rhi::ICommandRecorder& recorder, VkCommandBuffer) { graph.execute(&recorder); });
        AZURE_TEST_CHECK(views.submitted(serial));
        views.complete(serial);
        gpu.allocator.invalidate(buffer, 0, kProfileBytes);
        checkCube(static_cast<const float*>(buffer.mapped), distance, centerX);
    } catch (...) {
        gpu.allocator.destroyBuffer(buffer);
        throw;
    }
    gpu.allocator.destroyBuffer(buffer);
}
}

int main(int argc, char** argv) try {
    AZURE_TEST_CHECK(argc == 2);
    test::VulkanComputeFixture gpu(true);
    RenderContext base;
    base.rhi = gpu.backend.get();
    base.allocator = &gpu.allocator;
    base.device = gpu.device;
    base.physicalDevice = gpu.physical;
    base.graphicsQueueFamily = gpu.family;
    base.descriptorLimits = gpu.properties.limits;
    base.shadowMapSize = 32;
    base.cullingEnabled = false;
    base.computeShaders = true;
    base.rgba16fStorageImage = true;
    base.sceneColorFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    base.depthFormat = base.shadowFormat = VK_FORMAT_D32_SFLOAT;
    base.normalFormat = VK_FORMAT_R8G8B8A8_UNORM;
    base.shaderDirectory = argv[1];
    const auto assets = std::filesystem::path(AZURERENDER_TEST_SOURCE_DIR) / "assets_public";
    base.rampAtlasPath = (assets / "toon_ramp_atlas.ppm").string();
    {
        RenderViewService views(
            base, [](const std::string&) { return std::make_unique<CharacterSceneRenderer>(); },
            [&] { vkQueueWaitIdle(gpu.queue); });
        RenderViewDescriptor desc;
        desc.rendererId = "character";
        desc.sceneWorldCoordinates = true;
        desc.extent = {kProfileWidth, kProfileHeight};
        desc.cameraPosition = {0, 0, 5};
        desc.settings.faceSdfFeature = false;
        desc.settings.showcasePlatformFeature = false;
        desc.settings.sceneLightingEnabled = true;
        desc.settings.innerOutlineEnabled = desc.settings.silhouetteOutlineEnabled = false;
        desc.settings.characterPresentation = {false, false};
        desc.settings.antiAliasing = 0;
        desc.scene.resources.push_back({"surface", (assets / "scene_inspector/assets/cube.gltf").string()});
        scene::SceneNodeDesc node;
        node.id = node.resourceId = "surface";
        desc.scene.nodes.push_back(node);
        CameraViewDescriptor camera;
        camera.position = desc.cameraPosition;
        camera.target = desc.cameraTarget;
        camera.fov = 1.57079632679F;
        camera.nearPlane = desc.settings.cameraNear = 1.F;
        camera.farPlane = desc.settings.cameraFar = desc.settings.shadowDistance = 9.F;
        desc.settings.cameraView = camera;
        desc.profile = RendererProfile::named("depth-only");
        const auto depth = views.create(desc);
        AZURE_TEST_CHECK(views.describe(depth).at("outputFormat") == "depth");
        compare(gpu, base, views, depth, 1, 4, 32);
        views.setCamera(depth, {.5F, 0, 7}, {.5F, 0, 0});
        compare(gpu, base, views, depth, 2, 6, 30);
        views.clear();
        views.complete(2);
    }
    AZURE_TEST_CHECK(!gpu.errors.load() && !gpu.allocator.statistics().liveImages &&
                     !gpu.allocator.statistics().liveBuffers);
    std::cout << "Checked analytic cube depth over both frame slots, " << kProfilePixels * 2 << " D32 values\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
