#pragma once

#include "render/features/ocean/FftOceanFeature.hpp"
#include "render/features/ocean/ShoreTransport.hpp"
#include "render/SceneGeometryView.hpp"
#include "assets/GltfLoader.hpp"
#include "scene/SceneDescription.hpp"
#include "scene/RenderComponentSet.hpp"
#include "scene/ShorelineComponent.hpp"
#include "support/VulkanComputeFixture.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace azurerender::test {

// Read one world-space transect through the production solver. All three
// layers come from the same submission as the FFT, including retries.
inline void verifyShoreTransport(const char* shaders) {
    VulkanComputeFixture host(true);
    RenderContext context;
    context.rhi = host.backend.get();
    context.allocator = &host.allocator;
    context.shaderDirectory = shaders;
    context.maxFramesInFlight = 3;
    FftOceanFeature feature(64);
    feature.attach(context);

    auto components = std::make_shared<scene::RenderComponentSet>();
    auto snapshot = std::make_shared<scene::SceneDescription>();
    snapshot->nodes.emplace_back().renderComponents = components;
    SceneFrameData frame;
    frame.sceneSnapshot = snapshot;
    frame.camera.view.position = {};
    OceanSurfaceComponent sea;
    sea.cascadeCount = 4;
    sea.patchLengthMeters = 3.6F;
    sea.swellStrength = 0.F;
    sea.windSpeedMetersPerSecond = 0.F;
    ShorelineComponent bed;
    bed.landwardDegrees = 0.F;
    bed.beachGrade = .108F;
    bed.runupMeters = 2.72F;
    bed.depthMeters = 1.45F;
    bed.primaryBend = {1.25F, 24.2F, 0.F};
    bed.secondaryBend = {.35F, 7.1F, 0.F};

    using Texel = std::array<float, 4>;
    constexpr unsigned columns = 128;
    constexpr VkDeviceSize bytes = 3 * columns * sizeof(Texel);
    std::optional<FeatureBuffer> readback;
    readback.emplace(host.allocator, bytes, true, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    const auto& output = readback->value();
    unsigned submission = 0;
    float origin = 0, dx = 0;
    std::vector<RendererSceneState::Pickable> geometry;
    const auto capture = [&](double seconds, bool abandon = false, int sampleRow = 0) {
        components->values[OceanSurfaceComponent::kTypeId] = sea;
        components->values[ShorelineComponent::kTypeId] = bed;
        context.currentFrame = submission % context.maxFramesInFlight;
        frame.timeSeconds = seconds;
        feature.prepare(frame);
        RenderGraph graph;
        RenderGraphBlackboard board;
        board.publish(sceneGeometryView, SceneGeometryView{geometry});
        feature.declarePasses(graph, {}, context, board);
        const auto* shore = board.find(ocean::shoreField);
        if (bool(shore) != (bed.enabled && bed.beachGrade > 0.F))
            throw std::runtime_error("Unexpected shore simulation selection");
        if (!shore || abandon) {
            feature.onFrameAbandoned();
            return std::vector<Texel>{};
        }
        if (shore->surface.extent.width != columns) throw std::runtime_error("Shore strip width changed");
        origin = shore->grid[0];
        dx = shore->grid[2];
        VkCommandBuffer active{};
        const auto pass = graph.addCommandPass("read-shore", [&](auto& commands) {
            VkBufferImageCopy region{};
            region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 3};
            region.imageOffset.y = static_cast<int>(std::round(-shore->grid[1] / shore->grid[3])) + sampleRow;
            region.imageExtent = {columns, 1, 1};
            vkCmdCopyImageToBuffer(active, graph.image(shore->surface.resource),
                                   VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, output.buffer, 1, &region);
            commands.bufferBarrier({output.buffer, 0, bytes, VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT});
        });
        graph.use(pass, shore->surface.resource, RenderGraphUsage::TransferSrc, false);
        std::string error;
        if (!graph.compile(error)) throw std::runtime_error(error);
        host.submit([&](auto& commands, VkCommandBuffer handle) {
            active = handle;
            graph.execute(&commands);
        });
        feature.onFrameSubmitted(++submission);
        host.allocator.invalidate(output, 0, bytes);
        const auto* p = static_cast<const Texel*>(output.mapped);
        for (unsigned i = 0; i < 3 * columns; ++i)
            for (float x : p[i])
                if (!std::isfinite(x)) throw std::runtime_error("Nonfinite shallow-water field");
        for (unsigned i = 0; i < columns; ++i)
            if (p[i][0] < 0.F || std::hypot(p[i][1], p[i][2]) > 4.001F * p[i][0] ||
                p[i + columns][0] < 0.F || p[i + columns][0] > 1.001F ||
                p[i + columns][1] < 0.F || p[i + columns][1] > 1.001F)
                throw std::runtime_error("Invalid depth, discharge or foam coverage");
        return std::vector<Texel>(p, p + 3 * columns);
    };

    bed.enabled = false;
    capture(0.);
    bed.enabled = true;
    bed.beachGrade = 0.F;
    capture(0.);
    bed.beachGrade = .108F;
    for (int i = 0; i < 12; ++i) {
        auto row = capture(i / 30.);
        for (unsigned j = 0; j < columns; ++j) {
            const auto& h = row[j];
            if (std::abs(h[0] - std::max(0.F, -h[3])) > .0011F ||
                std::hypot(h[1], h[2]) > .0001F || row[j + columns][0] + row[j + columns][1] > .0001F)
                throw std::runtime_error("A still beach generated motion or foam without incoming waves");
        }
    }

    // No Gerstner component: only the long FFT bands can drive this test.
    sea.windSpeedMetersPerSecond = 12.F;
    const auto initial = capture(0.);
    float maxFront = -100.F, minFront = 100.F, maxFoam = 0.F, maxTrail = 0.F;
    float maxFlow = 0.F, minFlow = 0.F;
    std::vector<float> incident, shoal;
    std::vector<Texel> row;
    for (int i = 1; i <= 270; ++i) {
        row = capture(i / 30.);
        const auto elevation = [&](float x) {
            const auto& h = row.at(static_cast<unsigned>((x - origin) / dx));
            return h[0] + h[3];
        };
        incident.push_back(elevation(-8.F));
        shoal.push_back(elevation(-4.F));
        if (i <= 60) continue;
        float front = -100.F;
        for (unsigned j = 0; j < columns; ++j) {
            const float x = row[j][3] / bed.beachGrade;
            if (row[j][0] > .02F) front = x;
            if (x < -4.F) continue;
            maxFlow = std::max(maxFlow, row[j][1]);
            minFlow = std::min(minFlow, row[j][1]);
            const auto& foam = row[j + columns];
            maxFoam = std::max(maxFoam, foam[0]);
            maxTrail = std::max(maxTrail, foam[1] - foam[0]);
        }
        minFront = std::min(minFront, front);
        maxFront = std::max(maxFront, front);
    }
    // A stationary front, or the same FFT height copied directly under
    // every vertex, cannot pass this finite propagation delay check.
    float best = -1.F;
    int lag = 0;
    for (int offset = -60; offset <= 60; ++offset) {
        double x = 0, y = 0, xx = 0, xy = 0, yy = 0;
        constexpr int samples = 150;
        for (int i = 60; i < 60 + samples; ++i) {
            const double a = incident[i], b = shoal[i + offset];
            x += a; y += b; xx += a * a; xy += a * b; yy += b * b;
        }
        const double norm = std::sqrt(std::max(0., (samples * xx - x * x) * (samples * yy - y * y)));
        const auto correlation = static_cast<float>((samples * xy - x * y) / std::max(1.e-9, norm));
        if (correlation > best) { best = correlation; lag = offset; }
    }
    std::cout << "FFT-only shoreline range " << minFront << " to " << maxFront
              << " m, discharge " << minFlow << " to " << maxFlow
              << ", lag " << lag << " frames, correlation " << best << ", roller " << maxFoam
              << ", residual excess " << maxTrail << '\n';
    if (best < .5F || lag < 6 || lag >= 60)
        throw std::runtime_error("Missing shoreward delay between the FFT boundary and the shoal");
    if (maxFront > bed.runupMeters || maxFront - minFront < .5F || minFlow > -.02F ||
        maxFlow < .04F || maxFoam < .1F || maxTrail < .01F)
        throw std::runtime_error("FFT did not drive the shallow-water front and foam");
    capture(15., true);
    if (row != capture(9.)) throw std::runtime_error("Paused or abandoned frame advanced the shore");
    bed.foamStrength = .4F;
    bed.bottomVisibility = .2F;
    if (row != capture(9.)) throw std::runtime_error("Optical changes discarded hydraulic history");
    frame.camera.view.position[2] -= 1.F;
    if (row != capture(9.)) throw std::runtime_error("Alongshore tracking moved retained water");
    frame.camera.view.position = {};
    if (initial != capture(0.)) throw std::runtime_error("Seeking backwards retained future water");
    // A translated, emergent slab stands in a straight beach. Its top
    // intersects the waves, although the opaque depth pass never runs here.
    bed.primaryBend[0] = bed.secondaryBend[0] = 0.F;
    sea.windDirectionDegrees = 0.F;
    sea.windSpeedMetersPerSecond = 0.F;
    sea.waterLevelMeters = .75F;
    LoadedAsset rock;
    rock.vertices.resize(4);
    rock.vertices[0].position = {-.65F, .55F, -.8F};
    rock.vertices[1].position = {-.65F, .55F,  .8F};
    rock.vertices[2].position = { .65F, .55F,  .8F};
    rock.vertices[3].position = { .65F, .55F, -.8F};
    rock.indices = {0, 1, 2, 2, 3, 0};
    rock.primitives.push_back({0, 6, 0});
    rock.materials.resize(1);
    auto obstacle = std::make_shared<scene::RenderComponentSet>();
    auto& node = snapshot->nodes.emplace_back();
    node.id = "breakwater";
    node.renderComponents = obstacle;
    auto model = scene::identityMatrix();
    model[12] = -3.5F;
    model[13] = sea.waterLevelMeters;
    geometry.push_back({node.id, &rock, model});
    const auto plain = capture(0.);
    const auto column = [&](float x) { return static_cast<unsigned>((x - origin) / dx); };
    const auto centre = column(-3.5F);
    if (plain[centre][0] < .3F) throw std::runtime_error("Unmarked mesh displaced water");
    obstacle->values[ShoreObstacleComponent::kTypeId] = ShoreObstacleComponent{};
    for (int i = 0; i < 8; ++i) {
        const auto still = capture(i / 30.);
        if (std::abs(still[centre][3] - .55F) > .001F || still[centre][0] != 0.F)
            throw std::runtime_error("Shallow water passed through the translated breakwater");
        for (unsigned k = 0; k < columns; ++k)
            if (std::hypot(still[k][1], still[k][2]) > .0001F || still[k + columns][0] > .0001F)
                throw std::runtime_error("Still water beside a solid generated motion or foam");
    }
    obstacle->values[ShoreObstacleComponent::kTypeId] = ShoreObstacleComponent{false};
    if (capture(0.) != plain) throw std::runtime_error("Disabling an obstacle left a stale bed");
    obstacle->values[ShoreObstacleComponent::kTypeId] = ShoreObstacleComponent{};
    geometry.front().model[13] -= .65F;
    auto submerged = capture(0.);
    if (std::abs(submerged[centre][0] - .1F) > .001F || std::abs(submerged[centre][3] + .1F) > .001F)
        throw std::runtime_error("A submerged shelf was treated as a vertical wall");
    geometry.front().model = model;
    sea.windSpeedMetersPerSecond = 12.F;
    sea.swellStrength = .45F;
    node.visible = false;
    std::vector<float> openFlow;
    const auto lee = column(-2.55F);
    const auto face = column(-4.28F);
    constexpr int steps = 210;
    for (int i = 0; i <= steps; ++i)
        openFlow.push_back(capture(i / 30.)[lee][1]);
    node.visible = true;
    float split = 0.F, leeChange = 0.F, wetFace = 0.F;
    for (int i = 0; i <= steps; ++i) {
        const auto mid = capture(i / 30.);
        const auto& solid = mid[centre];
        if (solid[0] != 0.F || solid[1] != 0.F || solid[2] != 0.F ||
            mid[centre + columns][0] != 0.F || mid[centre + columns][1] != 0.F)
            throw std::runtime_error("Discharge or foam crossed an emergent solid");
        if (i < 30) continue;
        leeChange = std::max(leeChange, std::abs(mid[lee][1] - openFlow[i]));
        wetFace = std::max(wetFace, mid[face + columns][0]);
        const auto low = capture(i / 30., false, -5);
        const auto high = capture(i / 30., false, 4);
        if (mid[face][1] > .01F)
            split = std::max(split, std::min(-low[face][2], high[face][2]));
    }
    std::cout << "Reef split " << split << ", lee change " << leeChange << ", face foam " << wetFace << '\n';
    if (split < .005F || leeChange < .02F || wetFace < .05F)
        throw std::runtime_error("Expected lateral diversion, a wake and impact foam");
    const auto stopped = capture(steps / 30.);
    geometry.front().model[12] -= 2.F;
    capture(steps / 30., true);
    geometry.front().model = model;
    if (capture(steps / 30.) != stopped)
        throw std::runtime_error("An abandoned placement displaced the current water");
    frame.camera.view.position[2] = -27.F;
    if (capture(steps / 30.) != stopped)
        throw std::runtime_error("Recentring the obstacle cache discarded an overlapping wake");
    readback.reset();
    feature.detach(context);
    if (host.errors.load() || host.allocator.statistics().liveBuffers || host.allocator.statistics().liveImages)
        throw std::runtime_error("Shore validation or resource lifetime failure");
}

} // namespace azurerender::test
