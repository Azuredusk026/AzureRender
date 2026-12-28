#pragma once

#include "render/PrimitiveOpacity.hpp"
#include "scene/MaterialEmission.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <stdexcept>

namespace azurerender {

// Sparse per-frame gains keyed by local material index and physical instance.
// A recorded run shares both opacity and emission, including indirect draws.
class MaterialEmissionRuns {
  public:
    void bind(std::uint32_t instance, std::uint32_t slot, float gain) {
        if (!std::isfinite(gain) || gain < 0.F || gain > scene::MaterialEmission::kMaxGain)
            throw std::invalid_argument("Material emission gain outside the supported range");
        if (!slots_[slot].emplace(instance, gain).second)
            throw std::invalid_argument("Multiple emission controls for one instance slot");
    }

    void validate(std::size_t count) const {
        for (const auto& pair : slots_)
            if (!pair.second.empty() && pair.second.rbegin()->first >= count)
                throw std::logic_error("Material emission instance outside snapshot");
    }

    template <class Emit>
    void forEach(std::uint32_t slot, PrimitiveOpacityRun span, Emit&& emit) const {
        if (!span.instanceCount) return;
        const auto found = slots_.find(slot);
        if (found == slots_.end()) {
            emit(span, 1.F);
            return;
        }
        const auto& values = found->second;
        const auto end = std::uint64_t(span.firstInstance) + span.instanceCount;
        auto it = values.lower_bound(span.firstInstance);
        if (it == values.end() || it->first >= end) {
            emit(span, 1.F);
            return;
        }
        std::uint64_t cursor = span.firstInstance;
        const auto output = [&](std::uint64_t next, float gain) {
            if (cursor < next)
                emit(PrimitiveOpacityRun{static_cast<std::uint32_t>(cursor),
                                         static_cast<std::uint32_t>(next - cursor), span.opacity}, gain);
            cursor = next;
        };
        while (it != values.end() && it->first < end) {
            if (it->second == 1.F) {
                ++it;
                continue;
            }
            output(it->first, 1.F);
            const float gain = it->second;
            auto next = cursor;
            do {
                ++next;
                ++it;
            } while (it != values.end() && next < end && it->first == next && it->second == gain);
            output(next, gain);
        }
        output(end, 1.F);
    }

  private:
    std::map<std::uint32_t, std::map<std::uint32_t, float>> slots_;
};
} // namespace azurerender
