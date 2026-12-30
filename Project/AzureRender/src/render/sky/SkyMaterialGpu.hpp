#pragma once
#include "render/sky/SkyLayerUniform.hpp"
#include "render/sky/SkyMaterial.hpp"
#include "render/SampledTextureCache.hpp"
#include "rhi/IGpuAllocator.hpp"

namespace azurerender {
struct alignas(16) SkyViewData {
    std::array<float, 4> right{}, up{}, forward{}, color{}, parameters{};
    SkyDetailUniform detail;
};
static_assert(sizeof(SkyViewData) == 16 * 16);

// Immutable image bindings, a separate uniform per frame slot and no global
// sampler state. Pass-compatible pipelines are owned by the view.
class SkyMaterialGpu final {
public:
    SkyMaterialGpu(rhi::IRhi& backend, rhi::IGpuAllocator& allocator);
    ~SkyMaterialGpu();
    SkyMaterialGpu(const SkyMaterialGpu&) = delete;
    SkyMaterialGpu& operator=(const SkyMaterialGpu&) = delete;
    void load(const SkyMaterial&, std::uint32_t slots);
    void update(std::uint32_t slot, const SkyMaterial*, const SkyViewData&, float farPlane,
                const SkyMaterial::RGB& eye);
    void draw(rhi::ICommandRecorder&, std::uint32_t slot, VkPipeline) const;
    bool accepts(const SkyMaterial& material) const {
        return material.images && (material.images == images_ ||
            (images_ && !images_->fingerprint.empty() && material.images->fingerprint == images_->fingerprint));
    }
    VkPipelineLayout layout() const { return layout_; }
    bool active(std::uint32_t slot) const { return slots_.at(slot).active; }

private:
    struct Slot {
        rhi::GpuBuffer uniform;
        VkDescriptorSet set{};
        bool active = false;
    };
    rhi::IRhi& rhi_;
    rhi::IGpuAllocator& allocator_;
    SampledTextureCache textures_;
    VkDescriptorSetLayout setLayout_{};
    VkDescriptorPool pool_{};
    VkPipelineLayout layout_{};
    std::vector<Slot> slots_;
    std::shared_ptr<const SkyImages> images_;
};
} // namespace azurerender
