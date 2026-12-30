#pragma once
#include "render/scene_passes/SceneFrameSets.hpp"

#include "render/scene_passes/ScenePipelineResources.hpp"
#include "render/scene_passes/SceneMaterialFrame.hpp"
#include "scene/RenderBatching.hpp"
#include <optional>

namespace azurerender {
struct SceneInstanceSnapshot;
struct SceneSubmissionCounters;
class SceneMaterialSampling;

// Stateless recorder. All inputs live through this call, including nested recordings.
class SceneOutlinePass final {
  public:
    enum class Target { Color, SnapshotDepth, ReferenceDepth };
    using Span = scene::InstanceSpan;
    struct Mesh {
        const LoadedAsset& asset;
        std::size_t materialBase;
        std::uint32_t textureBase;
    };
    struct Bindings {
        const ScenePipelineResources::Outline& outline;
        const std::array<ScenePipelineResources::Pair, 2>& reference;
        VkPipelineLayout layout;
        const SceneMaterialSampling& sampling;
        const std::vector<VkDescriptorSet>& sets;
        std::size_t materialCount;
        std::size_t slot;
        bool indexed;
        SceneFrameSets frame;
    };
    struct View {
        Target target;
        bool projection;
        bool stencil;
        const SceneMaterialFrame& material;
    };
    static constexpr std::uint32_t materialBytes = sizeof(MaterialPushConstants);
    static constexpr std::uint32_t featuresOffset = offsetof(MaterialPushConstants, materialFeatures);

    // The frame owner binds the global indexed set before ordinary draws.
    // A selected span preserves the interleaved snapshot depth order.
    template <class Resolve>
    static void record(const View& view, const Bindings& bindings, const SceneInstanceSnapshot& snapshot,
                       rhi::ICommandRecorder& commands, const std::vector<Span>& spans, Resolve&& resolve,
                       SceneSubmissionCounters* counters = nullptr,
                       std::optional<std::size_t> selected = {}) {
        if (view.target != Target::Color && !view.projection) return;
        for (auto i = selected.value_or(0); i < spans.size(); ++i) {
            const auto& span = spans[i];
            recordSpan(view, bindings, snapshot, commands, span, resolve(span.meshKey), counters);
            if (selected) break;
        }
    }

  private:
    static void recordSpan(const View&, const Bindings&, const SceneInstanceSnapshot&, rhi::ICommandRecorder&,
                           const Span&, Mesh, SceneSubmissionCounters*);
};
} // namespace azurerender
