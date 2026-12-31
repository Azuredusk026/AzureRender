#pragma once
#include "extensions/IExecutableRenderFeature.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <vector>
#include <stdexcept>

namespace azurerender::mesh {
// CPU dependencies are independent of graph events. For example, an SSR
// producer needs frozen instances, even when it declares an early pass.
enum class MeshPrepare { Instances, SceneState, Snapshot };
enum class MeshHistory { Independent, Motion };

class MeshFramePlan final {
public:
    void add(IExecutableRenderFeature& feature, MeshPrepare phase, MeshHistory history = MeshHistory::Independent) {
        if (std::find(active_.begin(), active_.end(), &feature) != active_.end())
            throw std::logic_error("Duplicate mesh frame feature");
        steps_.at(static_cast<std::size_t>(phase)).push_back({&feature, history});
        active_.push_back(&feature);
    }

    const std::vector<IExecutableRenderFeature*>& features() const noexcept { return active_; }

    void prepare(MeshPrepare phase, const SceneFrameData& frame) const {
        for (const auto& step : steps_.at(static_cast<std::size_t>(phase)))
            step.feature->prepare(frame);
    }

    void submitted(std::uint64_t serial, bool motionAdvanced) const noexcept {
        for (const auto& phase : steps_)
            for (const auto& step : phase) {
                if (motionAdvanced || step.history == MeshHistory::Independent)
                    step.feature->onFrameSubmitted(serial);
                else
                    step.feature->onFrameAbandoned();
            }
    }

    void abandoned() const noexcept {
        for (auto* feature : active_) feature->onFrameAbandoned();
    }

private:
    struct Step {
        IExecutableRenderFeature* feature;
        MeshHistory history;
    };
    std::array<std::vector<Step>, 3> steps_;
    std::vector<IExecutableRenderFeature*> active_;
};
} // namespace azurerender::mesh
