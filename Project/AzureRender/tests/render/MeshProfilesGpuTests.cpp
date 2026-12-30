#include "render/RenderViewService.hpp"
#include "scene/RenderComponentSet.hpp"
#include "scene/SkyLayer.hpp"
#include "SkyMaterialFixture.hpp"
#include "SkyImageUploadCases.hpp"
#include "SkyCardRenderer.hpp"
#include "scenes/CharacterSceneRenderer.hpp"
#include "../support/VulkanComputeFixture.hpp"
#include "../support/Check.hpp"

#include <algorithm>
#include <cstring>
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

using Rgba = std::array<std::uint8_t, 4>;
using Pixels = std::array<Rgba, kProfilePixels>;
static_assert(sizeof(Pixels) == kProfileBytes);

void compare(test::VulkanComputeFixture& gpu, RenderContext& base, RenderViewService& views,
             RenderViewHandle view, std::uint64_t serial, int distance, int centerX, Pixels* color = nullptr) {
    SceneFrameData frame;
    base.currentFrame = serial % 2;
    views.request(view);
    RenderGraph graph;
    views.schedule(graph, frame, base, serial);
    const auto sample = views.sampleForGraph(view, graph, serial);
    AZURE_TEST_CHECK(sample && sample->view && sample->layout == (color ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
                                    : VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL));
    const auto input = sample->resource;
    const VkImageAspectFlags expectedAspect = color ? VK_IMAGE_ASPECT_COLOR_BIT : VK_IMAGE_ASPECT_DEPTH_BIT;
    AZURE_TEST_CHECK(graph.resources().at(input).initial.aspectMask == expectedAspect);
    const auto passCount = [&](const char* name) {
        return std::count_if(graph.passes().begin(), graph.passes().end(),
                             [&](const auto& p) { return p.name == name; });
    };
    if (color) {
        AZURE_TEST_CHECK(passCount("mesh-depth-only") == 0);
    } else {
        AZURE_TEST_CHECK(passCount("mesh-depth-only") == 1 && passCount("character-main") == 0);
        AZURE_TEST_CHECK(passCount("character-opaque-depth") == 0);
    }
    auto buffer = gpu.allocator.createBuffer(kProfileBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true);
    try {
        const auto copy = graph.addCommandPass("read-profile", [&](rhi::ICommandRecorder& commands) {
            if (color) commands.copyImageToBuffer(graph.image(input), buffer.buffer, {kProfileWidth, kProfileHeight});
            else commands.copyDepthImageToBuffer(graph.image(input), buffer.buffer, {kProfileWidth, kProfileHeight});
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
        const auto ready = graph.addPass("restore-profile");
        graph.dependsOn(ready, copy);
        graph.use(ready, input, RenderGraphUsage::Sampled, false);
        std::string error;
        if (!graph.compile(error)) throw std::runtime_error(error);
        gpu.submit([&](rhi::ICommandRecorder& recorder, VkCommandBuffer) { graph.execute(&recorder); });
        AZURE_TEST_CHECK(views.submitted(serial));
        views.complete(serial);
        gpu.allocator.invalidate(buffer, 0, kProfileBytes);
        if (color) std::memcpy(color->data(), buffer.mapped, sizeof(*color));
        else checkCube(static_cast<const float*>(buffer.mapped), distance, centerX);
    } catch (...) {
        gpu.allocator.destroyBuffer(buffer);
        throw;
    }
    gpu.allocator.destroyBuffer(buffer);
}
void checkMappedSky(test::VulkanComputeFixture& gpu, RenderContext& base, RenderViewService& views,
                    RenderViewDescriptor desc, const std::filesystem::path& assets) {
    desc.rendererId = "test-sky";
    desc.scene.resources.clear();
    desc.scene.nodes.at(0).resourceId.clear();
    desc.settings.characterPresentation.backgroundEnabled = true;
    desc.settings.sky.color = {0, 0, 0};
    desc.profile = RendererProfile::named("standard-3d");
    scene::SkyLayer sky;
    sky.cloudColor = {0, 0, 1};
    auto components = std::make_shared<scene::RenderComponentSet>();
    components->values.emplace(scene::SkyLayer::kTypeId, sky);
    desc.scene.nodes.at(0).renderComponents = components;
    constexpr int layers = 20;
    std::array<Pixels, layers> captures{};
    for (int layer = 0; layer < layers; ++layer) {
        if (layer == 9) desc.settings.cameraView->farPlane = desc.settings.cameraFar = 36.F;
        if (layer == 4 || layer == 5 || layer == 10 || layer == 12 || layer == 16 || layer == 19) {
            if (layer == 10) {
                sky.cloudLighting = 1;
                sky.cloudHighlightColor = {1, 0, 0};
                sky.cloudLightDirection = {0, 0, 1};
                sky.cloudSunHighlightFalloff = 1;
            }
            sky.gradientMix = layer == 4 || layer == 16 ? 1.F : 0.F;
            if (layer == 19) sky.highAltitudeCloudColor = {0, 0, 1};
            sky.horizonColor = {};
            sky.zenithColor = {1, 0, 0};
            if (layer == 12) {
                sky.gradientMix = 1;
                sky.horizonColor = {1, .25F, 0};
                sky.zenithColor = {0, .5F, 1};
                sky.cloudLighting = 0;
            }
            auto next = std::make_shared<scene::RenderComponentSet>();
            next->values.emplace(scene::SkyLayer::kTypeId, sky);
            desc.scene.nodes.at(0).renderComponents = next;
        }
        if (layer == 3) desc.settings.grade.toneMappingEnabled = false;
        desc.settings.sky.material = test::skyFixture(assets, layer);
        const auto view = views.create(desc);
        AZURE_TEST_CHECK(views.describe(view).at("outputFormat") == "rgba8-linear");
        compare(gpu, base, views, view, 3 + layer, 0, 0, &captures[layer]);
        views.clear();
        views.complete(3 + layer);
    }
    // Three different sky materials must cover every background texel in
    // the top strip, including the viewport corners. No material can
    // affect a single opaque pixel or leak below the stellar horizon.
    for (unsigned x = 0; x < kProfileWidth; ++x) {
        for (unsigned y = 4; y < 12; ++y)
            for (unsigned channel = 0; channel < 3; ++channel) {
                const auto& pixel = captures[channel][x + kProfileWidth * y];
                AZURE_TEST_CHECK(pixel[channel] > 100 && pixel[(channel + 1) % 3] < 8 &&
                                 pixel[(channel + 2) % 3] < 8);
            }
        AZURE_TEST_CHECK(captures[0][x + kProfileWidth * 40][0] < 4);
    }
    for (unsigned x = 26; x < 38; ++x)
        for (unsigned y = 18; y < 30; ++y) {
            const auto i = x + kProfileWidth * y;
            AZURE_TEST_CHECK(captures[0][i] == captures[1][i] && captures[0][i] == captures[2][i]);
            AZURE_TEST_CHECK(captures[0][i][0] > 12 && captures[0][i][0] == captures[0][i][1] &&
                             captures[0][i][1] == captures[0][i][2]);
        }
    // With a 90-degree vertical FOV and a 5 m scale height, optical depth
    // is the exact integral of exp(-altitude * distance / 5) over 40 m.
    // Check all elevations outside the foreground, including below the horizon.
    constexpr int column = 12;
    for (unsigned y = 0; y < kProfileHeight; ++y) {
        const double rx = (column + .5 - kProfileWidth * .5) / (kProfileHeight * .5);
        const double ry = (kProfileHeight * .5 - y - .5) / (kProfileHeight * .5);
        const double falloff = std::max(0., 8. * ry / std::sqrt(1. + rx * rx + ry * ry));
        const double depth = falloff == 0. ? 1. : -std::expm1(-falloff) / falloff;
        const auto& p = captures[3][y * kProfileWidth + column];
        const double expected = 255. * (1. - std::exp(-depth));
        if (std::abs(p[1] - expected) > 2. || p[0] > 1 || p[2] > 1)
            throw std::runtime_error("Fog ray " + std::to_string(y) + " expected " + std::to_string(expected) +
                                     " got " + std::to_string(p[1]));
    }
    // At the horizon the radial coordinate is exactly .4. Away from
    // the horizon the stereographic factor is tan(zenithAngle / 2).
    unsigned moved = 0;
    for (unsigned y = 0; y < kProfileHeight; ++y) {
        const double x = (column + .5 - kProfileWidth * .5) / (kProfileHeight * .5);
        const double v = (kProfileHeight * .5 - y - .5) / (kProfileHeight * .5);
        const double sine = v / std::sqrt(1. + x * x + v * v);
        const double distance = .4 * std::sqrt(1. - sine * sine) / std::max(.5, 1. + sine);
        const double expected = 255. * std::max(0., 1. - 2. * distance * distance);
        const auto i = column + y * kProfileWidth;
        AZURE_TEST_CHECK(std::abs(captures[4][i][0] - expected) < 2);
        AZURE_TEST_CHECK(captures[5][i][2] > 252 && captures[5][i][0] < 2);
        for (unsigned layer : {6, 7})
            AZURE_TEST_CHECK(captures[layer][i][0] >= 32 && captures[layer][i][0] <= 65);
        if (std::abs(int(captures[6][i][0]) - captures[7][i][0]) > 3) ++moved;

        // Far Z is 9 for the first shell, 36 for the second. The latter
        // reaches the last colour for every ray and has a hard horizon.
        const double length = std::sqrt(1. + x * x + v * v);
        const double t = std::clamp((std::sqrt(9. * length) - 3.) * .5, 0., 1.);
        const double alpha = (.25 + .75 * t) * std::clamp(.6 - sine, 0., 1.);
        AZURE_TEST_CHECK(captures[8][i][0] == 0);
        AZURE_TEST_CHECK(std::abs(captures[8][i][1] - 255. * alpha * (1. - t)) < 2.);
        AZURE_TEST_CHECK(std::abs(captures[8][i][2] - 255. * alpha * t) < 2.);
        AZURE_TEST_CHECK(captures[9][i][0] == 0 && captures[9][i][1] == 0);
        AZURE_TEST_CHECK(std::abs(int(captures[9][i][2]) - (sine > 0. ? 0 : 153)) <= 1);

        // Normalized columns of 1/2 and 3/4, a red sun on the camera
        // axis and a blue base isolate cloud transmission from coverage.
        const double forward = .5 * (1. + 1. / length);
        AZURE_TEST_CHECK(std::abs(captures[10][i][0] - 255. * forward * .5) < 2.);
        AZURE_TEST_CHECK(std::abs(captures[11][i][0] - 255. * forward * .25 / std::exp(1.)) < 2.);
        AZURE_TEST_CHECK(captures[10][i][2] == 255 && captures[11][i][2] == 255);

        // Filter the endpoints in HSV, then interpolate in linear RGB.
        // Separate fog and cloud cards detect missed and double-applied tints.
        const auto verify = [&](int layer, std::array<double, 3> rgb) {
            for (int c = 0; c < 3; ++c) {
                const int actual = captures[layer][i][c];
                if (std::abs(actual - rgb[c] * 255.) > 2.)
                    throw std::runtime_error("Sky filter card " + std::to_string(layer) + " row " +
                                             std::to_string(y) + " channel " + std::to_string(c) + " expected " +
                                             std::to_string(rgb[c] * 255.) + " got " + std::to_string(actual));
            }
        };
        const double high = expected / 255.;
        verify(12, {.4 - .2 * high, .5 + .1 * high, .1 + .1 * high});
        verify(13, {.1, .1, .2});
        verify(14, {.225, .5, .15});
        verify(15, {.5625, .28125, .84375});

        // Eye at half radius above the centre. Derive elevation from the
        // sphere intersection, independent of the descriptor packing.
        const double travel = std::sqrt(.75 + .25 * sine * sine) - .5 * sine;
        const double elevation = .5 + travel * sine;
        const double radius2 = .16 * (1. - elevation) / (1. + elevation);
        verify(16, {std::max(0., 1. - 2. * radius2), 0, 0});
        verify(17, {high, 0, 0});

        // Both rows store (192,255,128,128) and (255,192,128,128).
        const auto mixWeight = [](double u) { return std::clamp(2. * u - .5, 0., 1.); };
        const auto offset = [](double value) { return (256. * value + 128. - 32768.) / 65536.; };
        const double extent = .2 / (length * std::max(.5, 1. + sine));
        const double w = mixWeight(.5 + x * extent);
        const double u = x * extent + (sine < -.5 ? 0. : offset(192. + 63. * w));
        const double vMap = -extent + (sine < -.5 ? 0. : offset(255. - 63. * w));
        verify(18, {std::max(0., 1. - 2. * (u * u + vMap * vMap)), 0, 0});

        // Map the cloud layer alone, then sample a repeating 2x2 cirrus map.
        const double cloudU = .5 + .2 * travel * x / (length * (1. + elevation));
        const double cirrusU = cloudU + offset(192. + 63. * mixWeight(cloudU));
        const double mass = (192. + 63. * (1. - std::abs(2. * cirrusU - 1.5))) / 255.;
        verify(19, {0, 0, 1. - std::exp(-mass)});
    }
    AZURE_TEST_CHECK(moved >= 12);
    for (unsigned layer = 4; layer < layers; ++layer)
        AZURE_TEST_CHECK(captures[layer][32 + 24 * kProfileWidth] == captures[3][32 + 24 * kProfileWidth]);
    std::cout << "Checked twenty sky views, 48 rays each, dome coordinates, filters, HDR fog, clouds, stars and occlusion\n";
}}

int main(int argc, char** argv) try {
    AZURE_TEST_CHECK(argc == 2);
    test::VulkanComputeFixture gpu(true);
    test::checkSkyImageUpload(gpu.allocator, *gpu.backend);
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
        RenderViewService backgrounds(
            base, [](const std::string&) { return std::make_unique<test::SkyCardRenderer>(); },
            [] {});
        checkMappedSky(gpu, base, backgrounds, desc, assets);
    }
    AZURE_TEST_CHECK(!gpu.errors.load() && !gpu.allocator.statistics().liveImages &&
                     !gpu.allocator.statistics().liveBuffers);
    std::cout << "Checked analytic cube depth over both frame slots, " << kProfilePixels * 2 << " D32 values\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
