#pragma once

#include "assets/GltfLoader.hpp"
#include "rhi/Rhi.hpp"
#include "scene/RenderBatching.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace azurerender {
struct RecordingBufferSet;

class SceneSurfaceOverlays final {
public:
    enum class Target { Color, Snapshot };
    struct Demand {
        std::array<bool, 2> streams{};
        void include(const AssetMaterial& material, bool vertexColor) noexcept;
        void include(const LoadedAsset& mesh) noexcept;
    };
    struct MeshView {
        const LoadedAsset& asset;
        std::uint32_t textureBase;
        std::size_t materialBase;
    };

    SceneSurfaceOverlays() = default;
    ~SceneSurfaceOverlays() { reset(); }
    SceneSurfaceOverlays(const SceneSurfaceOverlays&) = delete;
    SceneSurfaceOverlays& operator=(const SceneSurfaceOverlays&) = delete;

    // The backend outlives these pipelines. Descriptions and mesh data are borrowed only during calls.
    void initialize(rhi::IRhi& backend, const Demand& demand, const rhi::GraphicsPipelineDesc& color,
                    const rhi::GraphicsPipelineDesc& snapshot);
    void reset() noexcept;
    bool enabled() const noexcept { return pipelines_[0][0][0] || pipelines_[0][1][0]; }
    VkPipeline pipeline(Target target, bool vertexColor, bool doubleSided, bool mirrored) const noexcept;

    // Resolve the mesh and emit draws synchronously in snapshot order.
    template<class Resolve, class Draw>
    void record(Target target, rhi::ICommandRecorder& commands, const RecordingBufferSet& buffers,
                const std::vector<scene::InstanceSpan>& spans, Resolve&& resolve, Draw&& draw) const {
        if (!enabled()) return;
        for (const auto& span : spans) {
            const MeshView mesh = resolve(span.meshKey);
            if (!bind(commands, buffers, span.meshKey, mesh.asset)) continue;
            for (const auto& primitive : mesh.asset.primitives) {
                if (eligible(target, mesh.asset.materials[primitive.materialIndex]))
                    draw(mesh, primitive, span.firstInstance, span.instanceCount);
            }
        }
    }

private:
    static bool bind(rhi::ICommandRecorder&, const RecordingBufferSet&, std::uint32_t, const LoadedAsset&);
    static bool eligible(Target, const AssetMaterial&) noexcept;

    using FacingVariants = std::array<VkPipeline, 4>;
    using StreamVariants = std::array<FacingVariants, 2>;
    std::array<StreamVariants, 2> pipelines_{};
    rhi::IRhi* backend_ = nullptr;
};
} // namespace azurerender
