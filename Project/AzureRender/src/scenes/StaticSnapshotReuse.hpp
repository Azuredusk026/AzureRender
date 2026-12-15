#pragma once
#include "render/MaterialPipelinePolicy.hpp"
#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

namespace azurerender {
// Material descriptors and meshes are read-only during a load. Only opaque
// coverage without temporal, overlay or stencil effects participates.
inline bool staticSnapshotMaterial(const AssetMaterial& m) noexcept {
    return opaqueRadianceMaterial(m, 1.F) && !m.materialStencil.enabled &&
           !m.nprDiffuse.screenLightingNormal && !m.outlineSurface.present &&
           !(m.materialFeatures & ~std::uint32_t{MaterialFeatureNeutralFallback});
}

inline bool staticSnapshotGeometry(const LoadedAsset& mesh) noexcept {
    return !mesh.hasSkin && mesh.animations.empty() && !mesh.morphTargetCount && mesh.morphRanges.empty();
}



// Compare exact GPU input bits. Variable-sized fields carry a length prefix.
class StaticDrawFields {
public:
    template<class... T> void add(const T&... values) {
        static_assert((std::is_trivially_copyable_v<T> && ...));
        const auto first = bytes_.size();
        bytes_.resize(first + (sizeof(T) + ...));
        auto* out = bytes_.data() + first;
        ((std::memcpy(out, &values, sizeof(T)), out += sizeof(T)), ...);
    }
    template<class T> void sequence(const std::vector<T>& values) {
        static_assert(std::is_trivially_copyable_v<T>);
        add(values.size());
        if (values.empty()) return;
        const auto first = bytes_.size();
        bytes_.resize(first + values.size() * sizeof(T));
        std::memcpy(bytes_.data() + first, values.data(), values.size() * sizeof(T));
    }
    void clear() noexcept { bytes_.clear(); }
    std::size_t capacity() const noexcept { return bytes_.capacity(); }
    bool operator==(const StaticDrawFields& rhs) const noexcept { return bytes_ == rhs.bytes_; }
private:
    std::vector<unsigned char> bytes_;
};
struct StaticDrawKey {
    StaticDrawFields shadow, opaque;
};
template<std::size_t Slots>
class StaticSnapshotReuse {
public:
    struct Hits { bool shadow = false, opaque = false; };
    StaticDrawKey begin() noexcept {
        scratch_.shadow.clear();
        scratch_.opaque.clear();
        return std::move(scratch_);
    }


    // The caller retires a frame slot before preparing it. Shadow history is
    // shared, so only the immediately preceding owner submission may feed it.
    Hits prepare(std::size_t slot, std::uint64_t preceding, StaticDrawKey key) {
        if (pending_) invalidate();
        if (slot >= Slots) {
            invalidate();
            return {};
        }
        const auto& old = slots_[slot];
        Hits hits;
        hits.shadow = preceding && preceding == lastSubmission_ && lastSlot_ &&
            slots_[*lastSlot_] && slots_[*lastSlot_]->shadow == key.shadow;
        hits.opaque = old && old->shadow == key.shadow && old->opaque == key.opaque;
        pending_.emplace(Pending{slot, std::move(key), hits});
        return hits;
    }
    void submit(std::uint64_t number) noexcept {
        if (!pending_ || !number || number <= lastSubmission_) {
            invalidate();
            return;
        }
        lastSubmission_ = number;
        lastSlot_ = pending_->slot;
        if (slots_[*lastSlot_]) scratch_ = std::move(*slots_[*lastSlot_]);
        slots_[*lastSlot_] = std::move(pending_->key);
        opaqueHits_ += pending_->hits.opaque;
        shadowHits_ += pending_->hits.shadow;
        pending_.reset();
    }
    void invalidate() noexcept {
        for (auto& item : slots_) item.reset();
        pending_.reset();
        lastSlot_.reset();
    }
    void abandon() noexcept { invalidate(); }
    std::uint64_t opaqueHits() const noexcept { return opaqueHits_; }
    std::uint64_t shadowHits() const noexcept { return shadowHits_; }
    bool opaqueReady() const noexcept { return pending_ && pending_->hits.opaque; }
    void redrawShadow() noexcept { if (pending_) pending_->hits.shadow = false; }
private:
    struct Pending {
        std::size_t slot;
        StaticDrawKey key;
        Hits hits;
    };
    StaticDrawKey scratch_;
    std::optional<Pending> pending_;
    std::array<std::optional<StaticDrawKey>, Slots> slots_;
    std::optional<std::size_t> lastSlot_;
    std::uint64_t lastSubmission_ = 0, opaqueHits_ = 0, shadowHits_ = 0;
};
} // namespace azurerender
