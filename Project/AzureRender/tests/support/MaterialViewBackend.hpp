#pragma once

#include "VulkanComputeFixture.hpp"
#include "rhi/VulkanPipelineCache.hpp"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <nlohmann/json.hpp>

namespace azurerender::test {

// Share compilation data across renderer lifetimes, never graphs or pixels.
// Only an explicit test directory and a complete shader fingerprint enable I/O.
class MaterialViewBackend final {
public:
    MaterialViewBackend(VulkanComputeFixture& host, const std::filesystem::path& shaders)
        : MaterialViewBackend(host, storage(shaders)) {}

    rhi::VulkanRhi& get() noexcept { return backend_; }

    void finish(nlohmann::json& report) {
        if (cache_.file().empty()) return;
        const auto usage = backend_.pipelineCacheUsage();
        const bool allHits = usage.requests && usage.requests == usage.feedback && usage.requests == usage.hits;
        if (!allHits || !cache_.retainLoadedCache()) cache_.flush();
        const auto& stats = cache_.statistics();
        report["pipelineCache"] = {
            {"loadedBytes", stats.loadedBytes}, {"writtenBytes", stats.writtenBytes},
            {"read", stats.readState}, {"write", stats.writeState},
            {"requests", usage.requests}, {"feedback", usage.feedback}, {"hits", usage.hits}};
    }

private:
    struct Storage {
        std::filesystem::path directory;
        std::uint64_t profile = 0;
    };

    static Storage storage(const std::filesystem::path& shaders) {
        const auto* root = std::getenv("AZURE_TEST_PIPELINE_CACHE");
        if (!root || !*root) return {};
        if (const auto profile = rhi::shaderCacheProfile(shaders))
            return {std::filesystem::u8path(root) / "material-views", *profile};
        return {};
    }

    static rhi::VulkanRhiOptions options(const VulkanComputeFixture& host, const rhi::VulkanPipelineCache& cache) {
        rhi::VulkanRhiOptions result;
        result.enabledFeatures = host.enabledFeatures;
        result.pipelineCache = cache.handle();
        result.loadedCacheBytes = cache.statistics().loadedBytes;
        return result;
    }

    MaterialViewBackend(VulkanComputeFixture& host, const Storage& target)
        : cache_(host.device, host.physical, target.directory, {}, target.profile),
          backend_(host.device, host.physical, host.queue, host.pool, host.allocator, options(host, cache_)) {
        if (!cache_.file().empty() && cache_.handle())
            backend_.enablePipelineCacheCheckpoints(cache_, std::chrono::seconds(8));
    }

    rhi::VulkanPipelineCache cache_;
    rhi::VulkanRhi backend_;
};
} // namespace azurerender::test
