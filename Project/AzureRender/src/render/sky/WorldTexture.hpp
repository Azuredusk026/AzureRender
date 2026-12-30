#pragma once
#include "render/EnvironmentAsset.hpp"
#include "rhi/IGpuAllocator.hpp"
#include "rhi/Rhi.hpp"
#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace azurerender {

// Shared upload for the standalone sky and the path tracer. The caller owns
// the image, view and sampler for the lifetime of its render view.
inline void uploadWorldTexture(rhi::IRhi& backend, rhi::IGpuAllocator& allocator, const EnvironmentImage& source,
                               rhi::GpuImage& image, VkImageView& view, VkSampler& sampler) {
    if (source.projection == EnvironmentProjection::CubeFaces || !source.width || !source.height)
        throw std::invalid_argument("World texture requires an equirectangular environment");
    auto levels = source.authoredMipLevels;
    if (!levels) {
        levels = 1;
        for (auto size = std::max(source.width, source.height); size > 1 && levels < 10; size >>= 1) ++levels;
    }
    constexpr auto format = VK_FORMAT_R16G16B16A16_SFLOAT;
    const bool generate = !source.authoredMipLevels && levels > 1;
    const auto bytes = source.rgba16f.size() * sizeof(std::uint16_t);
    auto staging = allocator.createBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
    try {
        std::memcpy(staging.mapped, source.rgba16f.data(), bytes);
        allocator.flush(staging, 0, bytes);
        image = allocator.createImage2D(source.width, source.height, format,
            VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
            (generate ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0), levels);
        backend.transitionImageLayout(image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, levels);
        backend.copyBufferToImage(staging, image, source.width, source.height, generate ? 1 : levels, 8);
        if (generate) backend.generateMipmaps(image, format, source.width, source.height, levels);
        else backend.transitionImageLayout(image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, levels);
    } catch (...) {
        allocator.destroyBuffer(staging);
        throw;
    }
    allocator.destroyBuffer(staging);
    view = backend.createImageView(image.image, format, VK_IMAGE_ASPECT_COLOR_BIT, levels);
    rhi::SamplerDesc desc;
    desc.addressV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    desc.maxLod = static_cast<float>(levels - 1);
    sampler = backend.createSampler(desc);
}

} // namespace azurerender
