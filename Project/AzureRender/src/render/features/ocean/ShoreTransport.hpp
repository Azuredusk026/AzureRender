#pragma once

#include "render/RenderContext.hpp"
#include "render/RenderGraphBlackboard.hpp"
#include "render/features/FeatureGpuResources.hpp"
#include "render/features/ocean/GerstnerSurface.hpp"
#include "render/features/ocean/ShoreObstacles.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <optional>
#include <vector>

namespace azurerender::ocean {

// World metres in the landward/tangential frame. Grid follows the camera
// along the coast by whole cells. The cross-shore origin is tied to the bed.
struct ShoreField {
    FeatureImageBinding surface;
    std::array<float, 4> grid;
    float width;
};
inline constexpr RenderGraphKey<ShoreField> shoreField{"environment.shore-field"};

class ShoreTransport final {
    using Four = std::array<float, 4>;
    static constexpr unsigned columns = ShoreObstacles::columns, rows = ShoreObstacles::rows, layers = 3;
    static constexpr std::size_t terrainBytes = columns * rows * sizeof(float);
    static constexpr float rowSpacing = .20F;
    static constexpr float gravity = 9.81F;
    static constexpr float speedLimit = 4.F;
    static constexpr float maxInterval = .1F;
    static constexpr int maxSteps = 16;

    // Matches ShoreInput and Step in ocean_shore.comp.
    struct Input {
        WaveTrain waves;
        Four lengths, bed, firstBend, secondBend, grid, incident, limits, wash;
    };
    struct Step {
        int source, destination, cascades, rowDelta;
        float dt, elapsed;
        int reset, obstacles;
    };
    static_assert(sizeof(Input) == 320 && sizeof(Step) == 32);

    struct Snapshot {
        Four bed, firstBend, secondBend;
        float depth;
        float origin, seconds, height, strength, longest, shortest, steepness, choppiness;
        unsigned swellCount, image;
        std::uint64_t terrain;

        bool compatible(const Snapshot& old) const {
            return bed == old.bed && firstBend == old.firstBend && secondBend == old.secondBend &&
                depth == old.depth && height == old.height && strength == old.strength &&
                longest == old.longest && shortest == old.shortest && steepness == old.steepness &&
                choppiness == old.choppiness && swellCount == old.swellCount && terrain == old.terrain;
        }
    };

public:
    explicit ShoreTransport(const RenderContext& context)
        : clamp_(*context.rhi, VK_FILTER_LINEAR), repeat_(*context.rhi, VK_FILTER_LINEAR, true),
          bindings_(*context.rhi, {
              {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT},
              {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT},
              {2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT},
              {3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT}},
              context.maxFramesInFlight, {VK_SHADER_STAGE_COMPUTE_BIT, sizeof(Step)}),
          kernel_(*context.rhi, context.shaderDirectory + "/ocean_shore.comp.spv", bindings_.layout(), 3) {
        using namespace textureUse;
        FeatureTextureBatch batch(*context.rhi);
        for (auto& image : images_)
            batch.add(image, VK_IMAGE_VIEW_TYPE_2D_ARRAY, {columns, rows, 1}, VK_FORMAT_R32G32B32A32_SFLOAT,
                      layers, 1, {computeRead | computeWrite, vertexRead | copySource});
        batch.commit();
        for (unsigned i = 0; i < context.maxFramesInFlight; ++i) {
            inputs_.push_back(std::make_unique<FeatureBuffer>(*context.allocator, sizeof(Input) + terrainBytes, true));
            uploads_.emplace_back();
            bindings_.buffer(i, 3, inputs_.back()->value());
        }
    }

    ShoreField schedule(RenderGraph& graph, const RenderContext& context, const FeatureImageBinding& waves,
                        const OceanSurfaceComponent& sea, const Four& lengths, const Four& bed,
                        const Four& firstBend, const Four& secondBend, const Four& shore,
                        float tangent, float seconds, bool spectrumChanged, const RenderGraphBlackboard& board,
                        const std::vector<std::string>& obstacleNodes) {
        const float origin = (std::floor(tangent / rowSpacing) - rows * .5F) * rowSpacing;
        const unsigned index = submitted_ ? 1u - submitted_->image : 0u;
        const float runup = firstBend[3];
        const float width = std::clamp(std::max(2.F * runup, .82F * shore[0] / bed[3]), 4.F, 24.F);
        const float margin = std::min(12.F, std::abs(firstBend[0]) + std::abs(secondBend[0])) + .75F;
        const float dx = std::max(.10F, (width + runup + 2.F * margin) / columns);
        const Four grid{-width - margin, origin, dx, rowSpacing};
        const auto slice = obstacles_.update(board, obstacleNodes, bed, grid, sea.waterLevelMeters);
        const Snapshot next{bed, firstBend, secondBend, shore[0], origin, seconds, sea.waveHeightMeters,
                            sea.swellStrength, sea.swellLongestMeters, sea.swellShortestMeters,
                            sea.swellSteepness, sea.choppiness, sea.swellCount, index, slice.revision};
        const float depthLimit = std::clamp(1.8F * width * bed[3], .6F, 12.F);
        const float fastest = speedLimit + std::sqrt(gravity * depthLimit);
        // Bound both characteristic speeds for the unsplit finite-volume update.
        const float safeStep = .88F / (fastest * (1.F / dx + 1.F / rowSpacing));
        const float elapsed = submitted_ ? seconds - submitted_->seconds : 0.F;
        const float offset = submitted_ ? (origin - submitted_->origin) / rowSpacing : 0.F;
        const bool reset = spectrumChanged || !submitted_ || !next.compatible(*submitted_) ||
            elapsed < 0.F || elapsed > std::min(maxInterval, safeStep * maxSteps) || std::abs(offset) >= rows;
        const int count = reset ? 0 : static_cast<int>(std::ceil(elapsed / safeStep));
        const float angle = sea.windDirectionDegrees * .01745329252F;
        const Input input{makeGerstnerWaves(sea), lengths, bed, firstBend, secondBend, grid,
                          {std::cos(angle), std::sin(angle), sea.waveHeightMeters, seconds},
                          {width, depthLimit, speedLimit, sea.foamPersistence}, shore};
        const auto slot = context.currentFrame;
        const auto& buffer = inputs_.at(slot)->value();
        std::memcpy(buffer.mapped, &input, sizeof(input));
        const auto region = std::make_pair(slice.revision, slice.row);
        const bool upload = slice.heights && uploads_[slot] != region;
        if (upload)
            std::memcpy(static_cast<char*>(buffer.mapped) + sizeof(input), slice.heights, terrainBytes);
        context.allocator->flush(buffer, 0, sizeof(input) + (upload ? terrainBytes : 0));
        if (upload) uploads_[slot] = region;
        const auto old = images_[1u - index]->import(graph, "ocean.shore-history");
        const auto field = images_[index]->import(graph, "ocean.shore-field");
        bindings_.sampled(slot, 0, waves, repeat_);
        bindings_.sampled(slot, 1, old, clamp_);
        bindings_.storage(slot, 2, field);
        const Step step{0, count & 1, static_cast<int>(sea.cascadeCount),
                        reset ? 0 : static_cast<int>(std::round(offset)),
                        count ? elapsed / count : 0.F, reset ? 0.F : elapsed, reset ? 1 : 0, slice.heights ? 1 : 0};
        const auto pass = graph.addCommandPass("ocean.shore-transport",
            [this, slot, index, count, step](auto& commands) {
                record(commands, slot, images_[index]->image(), count, step);
            });
        graph.setQueue(pass, RenderGraphQueue::AsyncCompute);
        graph.use(pass, waves.resource, RenderGraphUsage::ComputeSampled, false);
        graph.use(pass, old.resource, RenderGraphUsage::ComputeSampled, false);
        graph.use(pass, inputs_[slot]->import(graph, "ocean.shore-input", true), RenderGraphUsage::Storage, false);
        graph.use(pass, field.resource, RenderGraphUsage::Storage, true);
        pending_ = next;
        return {field, grid, width};
    }

    void submitted() noexcept {
        obstacles_.submitted();
        submitted_ = pending_;
        pending_.reset();
    }
    void abandoned() noexcept {
        obstacles_.abandoned();
        pending_.reset();
    }

private:
    void record(rhi::ICommandRecorder& commands, unsigned slot, VkImage image, int count, Step step) const {
        rhi::ImageBarrierDesc barrier{};
        barrier.image = image;
        barrier.oldLayout = barrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        barrier.srcStageMask = barrier.dstStageMask = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        barrier.srcAccessMask = barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        barrier.layerCount = layers;
        const auto dispatch = [&](unsigned phase) {
            kernel_.dispatch(commands, phase, bindings_.set(slot), step, columns / 8, rows / 8);
        };
        // Ping-pong within the destination. The submitted frame remains immutable,
        // including on retries. Layer 0 always holds the final depth and discharge.
        dispatch(0);
        for (int i = 0; i < count; ++i) {
            commands.imageBarrier(barrier);
            step.source = step.destination;
            step.destination = 1 - step.source;
            dispatch(1);
        }
        commands.imageBarrier(barrier);
        dispatch(2);
    }

    std::array<std::unique_ptr<FeatureTexture>, 2> images_;
    std::vector<std::unique_ptr<FeatureBuffer>> inputs_;
    ShoreObstacles obstacles_;
    std::vector<std::pair<std::uint64_t, int>> uploads_;
    FeatureSampler clamp_, repeat_;
    FeatureBindings bindings_;
    FeatureComputeKernel kernel_;
    std::optional<Snapshot> submitted_, pending_;
};

} // namespace azurerender::ocean
