#pragma once

#include "assets/GltfLoader.hpp"
#include "render/SampledTextureCache.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace azurerender {

// Resource registration and texture uploads are serialized by the loading host.
// After finish(), descriptor preparation and recording may borrow immutable bindings.
class SceneMaterialTable final {
public:
    static constexpr std::uint32_t sharedSlots = 2;
    static constexpr std::uint32_t materialSlots = 9;

    enum class CacheScope { Private, Shared };
    struct Range {
        std::size_t first;
        std::size_t count;
        std::uint32_t textureBase;
    };
    struct Bindings {
        SampledTextureBinding baseColor, normal, metallicRoughness, specularEmissive;
        SampledTextureBinding styleMask, matcap, hairData, faceSdf, shadowColorLut;
        [[nodiscard]] const SampledTextureBinding& slot(unsigned index) const;
    };

    SceneMaterialTable() = default;
    ~SceneMaterialTable() { clear(); }
    SceneMaterialTable(const SceneMaterialTable&) = delete;
    SceneMaterialTable& operator=(const SceneMaterialTable&) = delete;

    void initialize(std::shared_ptr<SampledTextureCache> cache, CacheScope scope, bool faceSdf);
    Range registerMesh(std::size_t key, std::size_t count);
    void upload(std::size_t index, unsigned slot, AssetMaterial& material);
    void finish();
    // All queued work and GPU users must have retired before clear().
    void clear() noexcept;

    [[nodiscard]] std::size_t size() const noexcept { return bindings_.size(); }
    [[nodiscard]] std::uint32_t slotCount() const noexcept {
        return sharedSlots + materialSlots * static_cast<std::uint32_t>(size());
    }
    [[nodiscard]] const Range& range(std::size_t key) const { return ranges_.at(key); }
    [[nodiscard]] std::size_t globalIndex(std::size_t key, std::size_t local) const;
    [[nodiscard]] const Bindings& at(std::size_t index) const { return bindings_.at(index); }
    [[nodiscard]] const std::vector<Bindings>& entries() const noexcept { return bindings_; }
    [[nodiscard]] const SampledTextureBinding& fallback() const { return at(0).baseColor; }
    [[nodiscard]] std::uint32_t faceSdfCount() const noexcept { return faceSdfTextureCount_; }
    [[nodiscard]] SampledTextureCache& cache() const;
    [[nodiscard]] bool initialized() const noexcept { return cache_ != nullptr; }

private:
    void uploadSlot(AssetMaterial& material, Bindings& target, unsigned slot);
    std::shared_ptr<SampledTextureCache> cache_;
    std::vector<Range> ranges_;
    std::vector<Bindings> bindings_;
    std::vector<std::uint16_t> uploaded_;
    std::size_t pending_ = 0;
    std::uint32_t faceSdfTextureCount_ = 0;
    CacheScope scope_ = CacheScope::Private;
    bool faceSdfPrepared_ = false;
    bool finished_ = false;
};
} // namespace azurerender
