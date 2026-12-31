#pragma once
#include <optional>

#include "scene/RenderBatching.hpp"
#include "render/IndexedIndirect.hpp"
#include "render/scene_passes/SceneMaterialFrame.hpp"
#include "render/MainLightShadowLayout.hpp"
#include "render/ObjectShadow.hpp"
#include "render/MaterialOriginInstances.hpp"
#include "render/MaterialEmissionRuns.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace azurerender {
struct RenderSettings;
struct SkyMaterial;
struct RecordingGizmoState {
    std::int32_t selectedPrimitive = -1;
    bool active = false;
    std::array<float, 3> translation{};
    std::array<float, 3> rotation{};
    std::array<float, 3> scale{1, 1, 1};
};
struct RecordingBufferSet {
    std::vector<VkBuffer> vertices;
    std::vector<VkBuffer> indices;
    std::vector<VkBuffer> vertexColors;
    VkBuffer transparentIndices = VK_NULL_HANDLE;
    VkBuffer conservativeIndirect = VK_NULL_HANDLE;
    VkBuffer radianceSelectionIndirect = VK_NULL_HANDLE;
    VkDeviceSize radianceFastOffset = 0;
    IndirectCommandMap conservative;
    bool multiDrawIndirect = false;
    std::uint32_t maxDrawIndirectCount = 1;
    std::vector<std::vector<std::size_t>> transparentPrimitives;
    VkImage outlineMaskImage = VK_NULL_HANDLE;
    VkFramebuffer outlineMaskFramebuffer = VK_NULL_HANDLE;
    VkExtent2D outlineMaskExtent{};
    std::vector<std::uint32_t> outlineMaskTiles;
};

// Per-view choices which affect both depth and color submissions. Every
// worker sees the same sampling flags, even when a later frame is prepared.
struct SceneDrawPolicy {
    static SceneDrawPolicy resolve(const RenderSettings&, MainLightShadowFilter fallback,
                                   std::uint32_t isolation, std::uint32_t effect, bool effectEnabled);

    SceneMaterialFrame material{};
    float timeSeconds = 0.F;
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
    std::uint32_t width = 0;
    bool screenReflection = false, primitiveIds = false, opaqueRadiance = false;
    bool screenRim = false, materialRim = false;
    std::optional<std::uint32_t> referenceNormalAxes;
    std::uint32_t isolation = 0, effect = 0;
    bool effectEnabled = true;
    bool sceneLightingEnabled = false, silhouetteOutlineEnabled = true;
    bool backgroundEnabled = true, platformEnabled = true;
    bool reflectionRequested = false, reflectionColor = false;
    std::uint32_t antiAliasing = 1, renderPath = 0, diagnosticView = 0;
    MainLightShadowFilter shadowFilter = MainLightShadowFilter::ContactHardening;
    std::array<float, 2> morphWeights{};
    float outlineWidthPixels = .8F;
    std::shared_ptr<const SkyMaterial> skyMaterial;
};

// Built by the view, then validated and published as const storage. Indices
// never borrow pointers from mutable frame preparation data.
struct SceneInstanceSnapshot final {
    SceneDrawPolicy draw;
    VkBuffer indirectBuffer = VK_NULL_HANDLE;
    std::uint32_t frameIndex = 0;
    RecordingGizmoState gizmo;
    RecordingBufferSet buffers;
    std::vector<scene::SceneInstance> instances;
    std::vector<std::uint32_t> visibleIndices;
    std::vector<scene::InstanceSpan> visibleSpans;
    std::vector<std::vector<scene::InstanceSpan>> shadowViewSpans;
    std::vector<std::size_t> indirectOffsets;
    std::vector<std::size_t> transparentOffsets;
    std::vector<std::vector<float>> nodeWorldOpacities;
    MaterialEmissionRuns emissionGains;
    std::vector<ObjectShadowPage> objectShadowPages;
    std::shared_ptr<const MaterialOriginInstances> materialOrigins;
    bool singlePassOpaqueActive = false;

    template <class Emit>
    void forEachMaterialRun(std::uint32_t node, std::uint32_t slot, std::uint32_t first, std::uint32_t count,
                            bool color, Emit&& emit) const {
        forEachPrimitiveOpacityRun(nodeWorldOpacities, node, first, count, [&](const PrimitiveOpacityRun& run) {
            if (color) emissionGains.forEach(slot, run, emit);
            else emit(run, MaterialEmissionValue{});
        });
    }

    [[nodiscard]] std::shared_ptr<const SceneInstanceSnapshot> freeze() && {
        validateForRecording();
        return std::make_shared<const SceneInstanceSnapshot>(std::move(*this));
    }

    void validateForRecording() const {
        emissionGains.validate(instances.size());
        if (materialOrigins && materialOrigins->physicalCount() != instances.size())
            throw std::logic_error("Snapshot material origins do not match physical instances");
        if (objectShadowPages.size() > kObjectShadowCapacity)
            throw std::logic_error("Snapshot object shadow capacity exceeded");
        std::array<bool, kObjectShadowCapacity> occupied{};
        for (const auto& page : objectShadowPages) {
            if (page.instanceIndex >= instances.size() || page.page >= kObjectShadowCapacity ||
                occupied[page.page])
                throw std::logic_error("Snapshot object shadow identity invalid");
            occupied[page.page] = true;
        }
        if (buffers.maxDrawIndirectCount == 0) throw std::logic_error("Snapshot indirect batch limit is zero");
        if (buffers.vertices.size() != buffers.indices.size())
            throw std::logic_error("Snapshot vertex/index resource counts differ");
        if (buffers.conservativeIndirect != VK_NULL_HANDLE) {
            const auto& mapping = buffers.conservative;
            if (mapping.offsets.size() != instances.size())
                throw std::logic_error("Snapshot conservative offsets incomplete");
            if (!mapping.offsets.empty() &&
                (mapping.offsets.front() != 0 || mapping.offsets.back() > mapping.slots.size() ||
                 !std::is_sorted(mapping.offsets.begin(), mapping.offsets.end())))
                throw std::logic_error("Snapshot conservative primitive ranges invalid");
        }
        if (!buffers.vertexColors.empty() && buffers.vertexColors.size() != buffers.vertices.size())
            throw std::logic_error("Snapshot vertex color resource count differs");
        if (buffers.outlineMaskImage != VK_NULL_HANDLE &&
            (buffers.outlineMaskFramebuffer == VK_NULL_HANDLE || !buffers.outlineMaskExtent.width ||
             !buffers.outlineMaskExtent.height || buffers.outlineMaskTiles.size() != instances.size()))
            throw std::logic_error("Snapshot outline mask ownership incomplete");
        for (const auto index : visibleIndices)
            if (index >= instances.size()) throw std::out_of_range("Snapshot visible index");
        if (transparentOffsets.size() != instances.size())
            throw std::logic_error("Snapshot transparent offsets incomplete");
        if (!nodeWorldOpacities.empty() && nodeWorldOpacities.size() != instances.size())
            throw std::logic_error("Snapshot node opacity instances incomplete");
        for (const auto& nodes : nodeWorldOpacities)
            for (const float opacity : nodes)
                if (!std::isfinite(opacity) || opacity < 0 || opacity > 1)
                    throw std::logic_error("Snapshot node opacity outside [0,1]");
        if (indirectBuffer != VK_NULL_HANDLE && indirectOffsets.size() != instances.size())
            throw std::logic_error("Snapshot indirect offsets incomplete");
        for (std::size_t i = 0; i < instances.size(); ++i)
            if (instances[i].sourceIndex != i || instances[i].meshKey >= buffers.vertices.size())
                throw std::logic_error("Snapshot instance resource mapping invalid");
        const auto validateSpans = [this](const auto& spans) {
            for (const auto& span : spans) {
                if (span.instanceCount == 0 || span.end() > instances.size())
                    throw std::out_of_range("Snapshot draw span");
                for (std::size_t i = span.firstInstance; i < span.end(); ++i)
                    if (instances[i].meshKey != span.meshKey)
                        throw std::logic_error("Snapshot draw span mixes mesh resources");
            }
        };
        validateSpans(visibleSpans);
        for (const auto& spans : shadowViewSpans)
            validateSpans(spans);
    }
};

} // namespace azurerender
