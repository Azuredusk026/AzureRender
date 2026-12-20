#pragma once
#include "render/ObjectShadow.hpp"
#include "rhi/Rhi.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace azurerender {
// Shadows retain their logical page numbers and texel sizes. An optional
// compact allocation removes unused trailing rows and columns only.
class ObjectShadowAtlas final {
public:
    static constexpr unsigned kWidth = kObjectShadowColumns * kObjectShadowTileSize;
    static constexpr unsigned kHeight = kObjectShadowRows * kObjectShadowTileSize;
    static constexpr VkDeviceSize kDepthBytes = VkDeviceSize(kWidth) * kHeight * 2;

    explicit ObjectShadowAtlas(rhi::IRhi& backend, bool compact = false)
        : backend_(backend), compact_(compact) {}
    ObjectShadowAtlas(const ObjectShadowAtlas&) = delete;
    ~ObjectShadowAtlas() {
        release(retired_);
        release(current_);
        if (pass_) backend_.destroyRenderPass(pass_);
    }

    void initialize() {
        if (pass_) throw std::logic_error("Object shadow pass is already initialized");
        rhi::RenderPassDesc desc;
        desc.attachments = {{VK_FORMAT_D16_UNORM, VK_IMAGE_LAYOUT_UNDEFINED,
                             VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, true, true, true}};
        desc.depthAttachment = 0;
        desc.externalReadDependency = true;
        pass_ = backend_.createRenderPass(desc);
    }

    void ensureImage(unsigned maximumDimension) { ensure(maximumDimension, {kWidth, kHeight}); }

    // Apply before serializing the per-frame records. Reference-camera world
    // projections and their calibrated UV radii require the full atlas.
    void prepare(unsigned maximumDimension, std::vector<ObjectShadowPage>& pages, bool reference) {
        if (pages.empty()) return;
        unsigned last = 0;
        for (const auto& page : pages) {
            if (page.page >= kObjectShadowCapacity)
                throw std::invalid_argument("Invalid logical object shadow page");
            last = std::max(last, page.page);
            reference = reference || page.referenceRaster;
        }
        VkExtent2D extent{kWidth, kHeight};
        if (compact_ && !reference && last < kObjectShadowColumns) {
            const unsigned columns = last == 0 ? 1U : last == 1 ? 2U : kObjectShadowColumns;
            extent = {columns * kObjectShadowTileSize, kObjectShadowTileSize};
        }
        ensure(maximumDimension, extent);
        if (!compact_) return;
        const float du = float(kObjectShadowTileSize) / float(current_.image.width);
        const float dv = float(kObjectShadowTileSize) / float(current_.image.height);
        for (auto& page : pages)
            page.gpu.atlasRect = {float(page.page % kObjectShadowColumns) * du,
                                  float(page.page / kObjectShadowColumns) * dv, du, dv};
    }

    // A slot's old descriptor can still be in flight until its fence has
    // completed. The caller updates only the recycled slot before collecting.
    template<std::size_t Slots>
    void collect(const std::array<VkImageView, Slots>& bound) {
        if (retired_.view && std::find(bound.begin(), bound.end(), retired_.view) == bound.end())
            release(retired_);
    }

    const rhi::GpuImage& image() const { return current_.image; }
    VkImageView view() const { return current_.view; }
    VkRenderPass renderPass() const { return pass_; }
    VkDeviceSize depthBytes() const {
        return (VkDeviceSize(current_.image.width) * current_.image.height
                + VkDeviceSize(retired_.image.width) * retired_.image.height) * 2;
    }
    rhi::RenderPassBeginDesc beginDescription() const {
        if (!current_.framebuffer) throw std::logic_error("Object shadow atlas has no image");
        rhi::RenderPassBeginDesc result;
        result.renderPass = pass_;
        result.framebuffer = current_.framebuffer;
        result.extent = {current_.image.width, current_.image.height};
        VkClearValue clear{};
        clear.depthStencil = {1, 0};
        result.clearValues = {clear};
        return result;
    }

private:
    struct Storage {
        rhi::GpuImage image{};
        VkImageView view{};
        VkFramebuffer framebuffer{};
    };
    rhi::IRhi& backend_;
    const bool compact_;
    VkRenderPass pass_{};
    Storage current_{}, retired_{};

    void ensure(unsigned maximumDimension, VkExtent2D extent) {
        if (!pass_) throw std::logic_error("Object shadow pass is not initialized");
        if (current_.image.image) {
            if (current_.image.width >= extent.width && current_.image.height >= extent.height) return;
            // Promote once, retaining at most one earlier allocation. Later
            // fluctuations never trigger a shrink or an allocation loop.
            extent = {kWidth, kHeight};
        }
        if (maximumDimension && (maximumDimension < extent.width || maximumDimension < extent.height))
            throw std::runtime_error("Object shadow atlas exceeds image dimension capacity");
        if (!backend_.supportsSampledImage(VK_FORMAT_D16_UNORM, true))
            throw std::runtime_error("Object shadow atlas requires sampled D16 with shared linear filtering");
        Storage next;
        try {
            next.image = backend_.allocator().createImage2D(extent.width, extent.height, VK_FORMAT_D16_UNORM,
                VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
            next.view = backend_.createImageView(next.image.image, VK_FORMAT_D16_UNORM, VK_IMAGE_ASPECT_DEPTH_BIT, 1);
            next.framebuffer = backend_.createFramebuffer({pass_, {next.view}, extent.width, extent.height});
        } catch (...) {
            release(next);
            throw;
        }
        retired_ = std::exchange(current_, next);
    }

    void release(Storage& resources) {
        if (resources.framebuffer) backend_.destroyFramebuffer(resources.framebuffer);
        if (resources.view) backend_.destroyImageView(resources.view);
        if (resources.image.image) backend_.allocator().destroyImage(resources.image);
        resources = {};
    }
};
}
