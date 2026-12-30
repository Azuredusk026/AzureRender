#pragma once

#include "render/PrimitiveOpacity.hpp"
#include "scene/MaterialEmission.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>

namespace azurerender {

struct MaterialEmissionValue {
    float gain = 1.F;
    using Color = std::array<float, 3>;
    std::optional<Color> tint;
    bool operator==(const MaterialEmissionValue& other) const noexcept {
        return gain == other.gain && tint == other.tint;
    }
};

// Sparse per-frame values keyed by local material index and physical instance.
// A recorded run shares both opacity and emission, including indirect draws.
class MaterialEmissionRuns {
  public:
    void bind(std::uint32_t instance, std::uint32_t slot, float gain,
              std::optional<MaterialEmissionValue::Color> tint = {}) {
        if (!std::isfinite(gain) || gain < 0.F || gain > scene::MaterialEmission::kMaxGain)
            throw std::invalid_argument("Material emission gain outside the supported range");
        if (tint) {
            for (const float c : *tint)
                if (!(c >= 0.F && c <= 1.F))
                    throw std::invalid_argument("Material emission color outside the supported range");
        }
        if (!slots_[slot].emplace(instance, MaterialEmissionValue{gain, tint}).second)
            throw std::invalid_argument("Multiple emission controls for one instance slot");
    }

    void validate(std::size_t count) const {
        for (const auto& pair : slots_)
            if (!pair.second.empty() && pair.second.rbegin()->first >= count)
                throw std::logic_error("Material emission instance outside snapshot");
    }

    [[nodiscard]] MaterialEmissionValue at(std::uint32_t instance, std::uint32_t slot) const noexcept {
        const auto row = slots_.find(slot);
        if (row == slots_.end()) return {};
        const auto found = row->second.find(instance);
        return found == row->second.end() ? MaterialEmissionValue{} : found->second;
    }

    template <class Emit>
    void forEach(std::uint32_t slot, PrimitiveOpacityRun span, Emit&& emit) const {
        if (!span.instanceCount) return;
        const auto found = slots_.find(slot);
        if (found == slots_.end()) {
            emit(span, MaterialEmissionValue{});
            return;
        }
        const auto& values = found->second;
        const auto end = std::uint64_t(span.firstInstance) + span.instanceCount;
        auto it = values.lower_bound(span.firstInstance);
        if (it == values.end() || it->first >= end) {
            emit(span, MaterialEmissionValue{});
            return;
        }
        std::uint64_t cursor = span.firstInstance;
        const auto output = [&](std::uint64_t next, const MaterialEmissionValue& value) {
            if (cursor < next)
                emit(PrimitiveOpacityRun{static_cast<std::uint32_t>(cursor),
                                         static_cast<std::uint32_t>(next - cursor), span.opacity}, value);
            cursor = next;
        };
        while (it != values.end() && it->first < end) {
            if (it->second == MaterialEmissionValue{}) {
                ++it;
                continue;
            }
            output(it->first, {});
            const auto& value = it->second;
            auto next = cursor;
            do {
                ++next;
                ++it;
            } while (it != values.end() && next < end && it->first == next && it->second == value);
            output(next, value);
        }
        output(end, {});
    }

  private:
    std::map<std::uint32_t, std::map<std::uint32_t, MaterialEmissionValue>> slots_;
};
} // namespace azurerender
