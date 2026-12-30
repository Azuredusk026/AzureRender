#pragma once

#include "assets/GltfLoader.hpp"
#include "assets/StylizedToon.hpp"
#include "assets/ToonEmissionTrack.hpp"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <vector>

namespace azurerender {

// Sorted global material slots. A snapshot owns only the sampled linear colors.
struct SceneEmissionFrame {
    struct Sample {
        std::size_t slot;
        ToonEmissionTrack::Color color;
    };
    std::vector<Sample> samples;

    [[nodiscard]] ToonEmissionTrack::Color at(std::size_t slot) const noexcept {
        const auto found = std::lower_bound(samples.begin(), samples.end(), slot,
            [](const Sample& sample, std::size_t index) { return sample.slot < index; });
        if (found != samples.end() && found->slot == slot) return found->color;
        return {1.F, 1.F, 1.F};
    }
};

class SceneEmissionTracks {
public:
    // Called in material-table registration order, after all substitutions.
    void append(std::size_t first, const std::vector<AssetMaterial>& materials) {
        for (std::size_t i = 0; i < materials.size(); ++i) {
            const auto& toon = materials[i].stylizedToon;
            if (!toon || !toon->emissionColorTrack) continue;
            const auto slot = first + i;
            if (slot < first || (!bindings_.empty() && bindings_.back().slot >= slot))
                throw std::logic_error("Unordered material emission slots");
            bindings_.push_back({slot, toon->emissionColorTrack});
        }
    }

    [[nodiscard]] SceneEmissionFrame sample(double seconds) const {
        SceneEmissionFrame result;
        result.samples.reserve(bindings_.size());
        for (const auto& entry : bindings_)
            result.samples.push_back({entry.slot, entry.track->sample(seconds)});
        return result;
    }

    void clear() noexcept { bindings_.clear(); }

private:
    struct Binding {
        std::size_t slot;
        std::shared_ptr<const ToonEmissionTrack> track;
    };
    std::vector<Binding> bindings_;
};

} // namespace azurerender
