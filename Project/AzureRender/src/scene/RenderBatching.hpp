#pragma once

#include "scene/Frustum.hpp"
#include "scene/TransformMath.hpp"
#include "scene/TransformParity.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace azurerender::scene {

// One drawable mesh occurrence for a frame. `sourceIndex` is the entity's
// stable ordering key so batch building stays deterministic frame to frame.
struct SceneInstance {
    azurerender::internal::Matrix4 model = identityMatrix();
    AxisAlignedBounds worldBounds{};
    std::uint32_t sourceIndex = 0;
    std::uint32_t meshKey = 0;
    std::string nodeId;
};

// Marks instances outside the frustum invisible. Returns the number of
// visible instances. Instance order is preserved; culling only filters.
[[nodiscard]] inline std::size_t appendVisibleInstances(const std::vector<SceneInstance>& instances,
                                                        const FrustumPlanes& frustum,
                                                        std::vector<const SceneInstance*>& visible) {
    visible.clear();
    for (const SceneInstance& instance : instances) {
        if (boundsInsideFrustum(frustum, instance.worldBounds.minimum, instance.worldBounds.maximum)) {
            visible.push_back(&instance);
        }
    }
    return visible.size();
}

struct InstanceSpan {
    std::uint32_t meshKey;
    std::uint32_t firstInstance;
    std::uint32_t instanceCount;

    [[nodiscard]] std::uint64_t end() const noexcept { return std::uint64_t(firstInstance) + instanceCount; }

    bool operator==(const InstanceSpan& other) const noexcept {
        return meshKey == other.meshKey && firstInstance == other.firstInstance &&
               instanceCount == other.instanceCount;
    }
};

// Append in the view's order. A missing instance is a hard boundary even if
// the mesh is unchanged. Two-sided shadow pipelines can ignore winding.
class InstanceSpanBuilder {
  public:
    enum class Facing { Preserve, TwoSided };

    explicit InstanceSpanBuilder(std::vector<InstanceSpan>& spans, Facing facing = Facing::Preserve)
        : spans_(spans), facing_(facing) {
        spans_.clear();
    }

    void append(const SceneInstance& instance) {
        const bool mirrored = facing_ == Facing::Preserve && mirroredTransform(instance.model);
        if (!spans_.empty() && spans_.back().meshKey == instance.meshKey && mirrored == previousMirrored_ &&
            spans_.back().end() == instance.sourceIndex) {
            ++spans_.back().instanceCount;
            return;
        }
        spans_.push_back({instance.meshKey, instance.sourceIndex, 1});
        previousMirrored_ = mirrored;
    }

  private:
    std::vector<InstanceSpan>& spans_;
    Facing facing_;
    bool previousMirrored_ = false;
};

[[nodiscard]] inline std::vector<InstanceSpan> visibleInstanceSpans(const std::vector<SceneInstance>& instances,
                                                                    const FrustumPlanes* frustum = nullptr) {
    std::vector<InstanceSpan> spans;
    InstanceSpanBuilder builder(spans);
    for (const auto& instance : instances) {
        const auto& bounds = instance.worldBounds;
        if (!frustum || boundsInsideFrustum(*frustum, bounds.minimum, bounds.maximum)) builder.append(instance);
    }
    return spans;
}

} // namespace azurerender::scene
