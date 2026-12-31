#pragma once

#include "assets/TextureMipChain.hpp"
#include "rhi/Rhi.hpp"

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace azurerender {
class ImmutableBytes;

// Borrowed descriptor values. The cache owns the native objects until clear().
struct SampledTextureBinding {
    VkImageView view = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
};

struct SampledTextureUpload {
    std::uint32_t width = 0, height = 0;
    VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;
    // Zero generates semantic CPU mips. Positive counts preserve authored data
    // or use the existing RHI mip path when only a base level is supplied.
    std::uint32_t mipLevels = 0;
    TextureFilterSemantic semantic = TextureFilterSemantic::Linear;
    float alphaCutoff = 0;
    rhi::SamplerDesc sampler = [] {
        rhi::SamplerDesc value;
        value.maxLod = VK_LOD_CLAMP_NONE;
        return value;
    }();
};

struct SampledTextureCacheStatistics {
    std::uint64_t requests = 0, hits = 0, uniqueTextures = 0;
    std::uint64_t requestedBytes = 0, residentBytes = 0, retainedPixelBytes = 0;
    std::uint64_t hashedPixelBytes = 0, copiedPixelBytes = 0, transferredPixelBytes = 0, discardedPixelBytes = 0;
    std::uint64_t releasedIdentityBytes = 0;
    std::uint64_t channelSavedBytes = 0, compactedTextures = 0;
    std::uint64_t referencedPixelBytes = 0;
    std::uint64_t retainedIdentityStorageBytes = 0, releasedIdentityStorageBytes = 0;
    double hashMs = 0, matchMs = 0, mipMs = 0, uploadMs = 0;
};

// Immutable RGBA8 material resources, scoped to one scene preparation and device.
// Calls are serialized by the loading host. All GPU uses must retire before
// clear() or destruction; bindings cannot outlive this owner.
class SampledTextureCache final {
public:
    SampledTextureCache(rhi::IGpuAllocator& allocator, rhi::IRhi& rhi,bool compactLinearChannels=true);
    ~SampledTextureCache();
    SampledTextureCache(const SampledTextureCache&) = delete;
    SampledTextureCache& operator=(const SampledTextureCache&) = delete;

    SampledTextureBinding acquire(const std::vector<std::uint8_t>& pixels,
                                  const SampledTextureUpload& upload);
    // A successful call consumes the input allocation. Failure preserves it.
    // Misses transfer the identity bytes; hits release redundant storage.
    SampledTextureBinding acquire(std::vector<std::uint8_t>&& pixels,
                                  const SampledTextureUpload& upload);
    SampledTextureBinding acquirePrepared(std::shared_ptr<const ImmutableBytes> pixels,
                                  const SampledTextureUpload& upload);
    // Deferred loaders may build descriptors immediately but must withhold
    // the entire view until the final upload fence signals. One pump per frame.
    bool beginStreaming(std::size_t frameBytes);
    bool pumpStreaming(bool acquisitionsFinished, std::size_t& uploadedBytes);
    // Finish acquisition and release CPU comparison bytes. Existing bindings
    // keep their native objects; further acquire calls fail without mutation.
    // Idempotent and serialized with acquire. clear() starts a writable cycle.
    void seal() noexcept;
    bool sealed() const noexcept { return sealed_; }
    void clear() noexcept;
    const SampledTextureCacheStatistics& statistics() const noexcept { return statistics_; }

private:
    SampledTextureBinding acquireImpl(const std::vector<std::uint8_t>* pixels,
                                     const SampledTextureUpload& upload,
                                     std::vector<std::uint8_t>* consumed,
                                     std::shared_ptr<const ImmutableBytes> prepared={});
    struct Entry;
    struct Stream;
    rhi::IGpuAllocator& allocator_;
    rhi::IRhi& rhi_;
    std::unordered_multimap<std::uint32_t, std::unique_ptr<Entry>> entries_;
    std::unique_ptr<Stream> stream_;
    bool sealed_ = false;
    bool compactLinearChannels_ = true;
    SampledTextureCacheStatistics statistics_;
};

} // namespace azurerender
