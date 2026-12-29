#include "DisplayBindings.hpp"

#include "render/BloomPyramid.hpp"
#include "render/RenderSettings.hpp"
#include "render/RenderTargetPool.hpp"

#include <cstring>
#include <filesystem>
#include <stdexcept>

namespace azurerender {
namespace {
constexpr auto sampled = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
constexpr auto uniform = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
constexpr auto depthRead = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
} // namespace

VkDescriptorSetLayout DisplayBindings::createLayout(rhi::IRhi& rhi) {
    std::vector<rhi::DescriptorBindingDesc> bindings;
    for (unsigned i = 0; i < 10; ++i)
        bindings.push_back({i, i == 4 ? uniform : sampled, 1, VK_SHADER_STAGE_FRAGMENT_BIT});
    return rhi.createDescriptorSetLayout(bindings);
}

DisplayBindings::DisplayBindings(rhi::IRhi& backend, VkDescriptorSetLayout layout, std::uint32_t frames)
    : rhi_(backend), slots_(frames) {
    if (!frames || !layout) throw std::invalid_argument("Display requires frame slots and a descriptor layout");
    try {
        const auto count = frames * 2;
        pool_ = rhi_.createDescriptorPool({{{sampled, 9 * count}, {uniform, count}}, count});
        sets_ = rhi_.allocateDescriptorSets(pool_, layout, count);
        for (auto& slot : slots_)
            slot.grid = rhi_.allocator().createBuffer(sizeof(GroundGridUniform), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, true);
    } catch (...) {
        release();
        throw;
    }
}

DisplayBindings::~DisplayBindings() { release(); }
void DisplayBindings::release() noexcept {
    if (pool_) rhi_.destroyDescriptorPool(pool_);
    for (auto& slot : slots_) if (slot.grid.buffer) rhi_.allocator().destroyBuffer(slot.grid);
}

void DisplayBindings::selectLut(const ColorGradingLutSettings& binding) {
    const auto path = binding.resolvedAsset.empty() ? std::filesystem::u8path(binding.asset) : binding.resolvedAsset;
    std::string key = "identity";
    if (!binding.asset.empty())
        key = path.generic_u8string() + ":" + binding.resourceFingerprint + ":" +
              std::to_string(std::filesystem::file_size(path)) + ":" +
              std::to_string(std::filesystem::last_write_time(path).time_since_epoch().count());
    if (current_ && key_ == key) return;
    const bool identity = binding.asset.empty();
    auto next = std::make_shared<ColorGradingLutGpu>(rhi_,
        identity ? makeIdentityColorGradingLut() : loadColorGradingLut(path),
        identity ? ColorGradingLutUpload::IdentityPlaceholder : ColorGradingLutUpload::Float32);
    current_ = std::move(next);
    key_ = std::move(key);
}

const ColorGradingLutGpu& DisplayBindings::lut() const {
    if (!current_) throw std::logic_error("Display LUT requested before frame preparation");
    return *current_;
}

VkDescriptorSet DisplayBindings::descriptor(std::uint32_t frame, bool bloom) const {
    if (!slots_.at(frame).lut) throw std::logic_error("Display descriptor requested before frame preparation");
    return sets_.at(2 * frame + unsigned(bloom));
}

void DisplayBindings::prepare(std::uint32_t frame, const DisplayImages& images,
                              const GroundGridUniform& grid, const ColorGradingLutSettings& binding) {
    auto& slot = slots_.at(frame);
    selectLut(binding);
    std::memcpy(slot.grid.mapped, &grid, sizeof(grid));
    rhi_.allocator().flush(slot.grid, 0, sizeof(grid));
    const auto& source = images.target;
    for (unsigned variant = 0; variant < 2; ++variant) {
        const auto set = sets_.at(2 * frame + variant);
        rhi_.writeDescriptorImage({set, 0, sampled, source.normalView, images.sampler});
        rhi_.writeDescriptorImage({set, 1, sampled, source.depthView, images.sampler, depthRead});
        rhi_.writeDescriptorImage({set, 2, sampled, images.shadowView, images.shadowSampler, depthRead});
        const auto color = !variant && images.sceneGraded ? images.sceneGraded : source.colorView;
        rhi_.writeDescriptorImage({set, 3, sampled, color, images.sampler});
        rhi_.writeDescriptorBuffer({set, 4, uniform, slot.grid.buffer, sizeof(grid)});
        rhi_.writeDescriptorImage({set, 5, sampled, current_->view(), current_->sampler()});
        rhi_.writeDescriptorImage({set, 6, sampled, source.maskView, images.sampler});
        for (unsigned i = 0; i < 2; ++i) {
            const auto view = images.temporal && images.temporal->hasDisplayMask()
                ? images.temporal->displayMaskView(i) : source.maskView;
            rhi_.writeDescriptorImage({set, 7 + i, sampled, view, images.sampler});
        }
        if (variant && images.bloom)
            rhi_.writeDescriptorImage({set, 9, sampled, images.bloom->view(images.index), images.bloom->sampler()});
        else rhi_.writeDescriptorImage({set, 9, sampled, source.colorView, images.sampler});
    }
    slot.lut = current_;
}
} // namespace azurerender
