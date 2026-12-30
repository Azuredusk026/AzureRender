#pragma once

#include "render/scene_passes/SceneDescriptorBindings.hpp"
#include "render/scene_passes/SceneMaterialTable.hpp"

#include <array>
#include <optional>

namespace azurerender {
class IrradianceClipmapGpu;
class ViewFogGpu;

// All views are synchronous borrows. Native resources outlive the frame fences.
class SceneDescriptorWriter final {
public:
    using Buffer = rhi::GpuBuffer;
    using Texture = SampledTextureBinding;
    using Owner = SceneDescriptorBindings;

    struct Projection {
        const Buffer& records;
        const std::vector<Texture>& masks;
    };
    struct Materials {
        const std::vector<SceneMaterialTable::Bindings>& entries;
        Texture environment, ramp;
        const Buffer& profiles;
        const Projection* projection;
    };
    struct Geometry {
        const Buffer& joints;
        const Buffer& vertices;
        const Buffer& targets;
        const Buffer& weights;
        const Buffer& instances;
        VkDeviceSize instanceRange;
    };
    struct Lighting {
        Texture probe;
        const Buffer* field;
        const IrradianceClipmapGpu* clipmap;
        const Buffer& irradiance;
        const Buffer& lights;
        const Buffer& headers;
        const Buffer& indices;
    };
    struct History {
        const Buffer& previous;
        const Buffer& current;
        const Buffer& inputs;
    };
    struct Visibility {
        VkImageView material, identity;
    };
    struct Shadows {
        Texture map;
        const Buffer& bounds;
        // Presence follows the descriptor layout. NullRhi can supply a null fallback view.
        std::optional<VkImageView> atlas;
        Visibility fallback;
        const History* history;
        bool depthMap = true;
    };
    struct Snapshot {
        Texture depth;
        VkImageView color, reflectionFallback;
        const ViewFogGpu* fog;
        VkImageView fogDepth;
        VkImageView planar{};
    };
    struct Surface {
        std::array<Texture, 4> attachments{};
        const Buffer* statistics{};
        const Buffer* selection{};
    };
    struct Radiance {
        const Buffer* opaque{};
        const Surface* surface{};
    };

    // Build the shared array once per pending pool. A fixed layout uses an empty array.
    SceneDescriptorWriter(rhi::IRhi&, Materials, bool indexed, std::uint32_t indexedReserve = 0);
    void writeDepthSlot(const Owner::Sets&, unsigned slot, Geometry) const;
    void writeSlot(const Owner::Sets&, unsigned slot, Geometry,
                   Lighting, Shadows, Snapshot, Radiance) const;

    // All slots have retired. Indexed layouts put the world at element 0
    // of binding 1. Fixed layouts dedicate binding 4 to the same sampler.
    static void updateEnvironment(rhi::IRhi&, const Owner&, bool indexed, Texture current, Texture replacement);

    // Runtime changes target only the retired slot of a published pool.
    static void updateGeometry(rhi::IRhi&, const Owner&, std::size_t slot, const Buffer& joints,
                               const Buffer& instances, const Buffer& weights, const Buffer* vertices);
    static void updateHistory(rhi::IRhi&, const Owner&, std::size_t slot, History);
    static void updateOutline(rhi::IRhi&, const Owner&, std::size_t slot, Texture);
    static void updateVisibility(rhi::IRhi&, const Owner&, std::size_t slot, Visibility, bool active, std::optional<bool>& bound);
    static void updateAtlas(rhi::IRhi&, const Owner&, std::size_t slot, VkImageView, VkImageView& bound);
    static void publishReflection(rhi::IRhi&, const Owner&, std::size_t slot, VkImageView,
                                  VkImageLayout, VkDescriptorSet resolve, bool& published);

private:
    void writeTextures(VkDescriptorSet, std::size_t material) const;

    rhi::IRhi& backend_;
    Materials materials_;
    std::uint32_t indexedReserve_ = 0;
    std::vector<VkDescriptorImageInfo> images_;
};
} // namespace azurerender
