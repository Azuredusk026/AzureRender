#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <vector>

namespace azurerender::rhi {
using PipelineCacheBytes=std::vector<std::uint8_t>;
struct PipelineCacheIdentity {
    std::uint32_t vendor=0,device=0,driver=0;
    std::array<std::uint8_t,16> uuid{};
    std::uint64_t profile=0;
};
// The device still validates every key. Partition the working set by the
// initial layout and sample mode so one saturated file cannot block all views.
struct PipelineCacheVariant {
    bool indexedTextures;
    bool multisampled;
    bool sharedLighting = false;
};
// Tools that only inspect shader content can omit the startup variant.
std::optional<std::uint64_t> shaderCacheProfile(
    const std::filesystem::path&, std::optional<PipelineCacheVariant> variant = std::nullopt) noexcept;
struct PipelineCacheLimits {
    std::uint64_t maximumFileBytes=128ULL*1024*1024;
    std::uint64_t maximumPoolBytes=256ULL*1024*1024;
    std::size_t maximumEntries=8;
    std::int64_t retentionSeconds=7*24*60*60;
};
std::optional<PipelineCacheBytes> encodePipelineCache(const PipelineCacheIdentity&,
    const PipelineCacheBytes&,std::uint64_t maximumBytes);
std::optional<PipelineCacheBytes> decodePipelineCache(const PipelineCacheIdentity&,
    const PipelineCacheBytes&,std::uint64_t maximumBytes);

// Owns only the vk1-*.azpc files in this dedicated directory. The payload is
// optional driver data; failure leaves pipeline creation on the empty-cache path.
class PipelineCacheStore final {
public:
    PipelineCacheStore(std::filesystem::path directory,PipelineCacheIdentity identity,
        PipelineCacheLimits limits={});
    std::filesystem::path file() const;
    PipelineCacheBytes load() const noexcept;
    bool save(const PipelineCacheBytes&) const noexcept;
    bool retain(std::uint64_t payloadBytes) const noexcept;
private:
    std::filesystem::path directory_;
    PipelineCacheIdentity identity_;
    PipelineCacheLimits limits_;
};
} // namespace azurerender::rhi
