#pragma once
#include "rhi/PipelineCacheStore.hpp"
#include <vulkan/vulkan.h>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace azurerender::rhi {
// runWithCaller joins every task before propagating an exception. The caller
// owns the cache and input descriptors until then, and releases partial results.
// Equal keys compile in input order so subsequent facing variants can hit
// the cache populated by the first creation of a shared program.
template<class Workers, class Key, class Create, class Destroy>
std::vector<VkPipeline> createPipelineBatch(Workers& workers, std::size_t count,
                                             Key key, Create create, Destroy destroy) {
    std::vector<VkPipeline> results(count, VK_NULL_HANDLE);
    using Group = std::decay_t<std::invoke_result_t<Key&, std::size_t>>;
    std::unordered_map<Group, std::size_t> slots;
    std::vector<std::vector<std::size_t>> groups;
    for (std::size_t i = 0; i < count; ++i) {
        const auto entry = slots.try_emplace(key(i), groups.size());
        if (entry.second) groups.emplace_back();
        groups[entry.first->second].push_back(i);
    }
    std::vector<typename Workers::Task> tasks;
    tasks.reserve(groups.size());
    for (const auto& group : groups)
        tasks.emplace_back([&, indices = &group](std::size_t) {
            for (auto i : *indices) results[i] = create(i);
        });
    try {
        workers.runWithCaller(std::move(tasks));
    } catch (...) {
        for (auto pipeline : results) if (pipeline) destroy(pipeline);
        throw;
    }
    return results;
}

struct VulkanPipelineCacheStatistics {
    std::uint64_t loadedBytes=0,writtenBytes=0;
    std::string readState="empty",writeState="not-requested";
};
// Borrows the device. Flush only after its pipeline-creation work has stopped,
// and destroy this owner before destroying the device.
class VulkanPipelineCache final {
public:
    VulkanPipelineCache(VkDevice,VkPhysicalDevice,std::filesystem::path directory,PipelineCacheLimits limits={},std::uint64_t profile=0);
    ~VulkanPipelineCache();
    VulkanPipelineCache(const VulkanPipelineCache&)=delete;
    VulkanPipelineCache& operator=(const VulkanPipelineCache&)=delete;
    VkPipelineCache handle() const noexcept{return cache_;}
    std::filesystem::path file()const{return store_.file();}
    const VulkanPipelineCacheStatistics& statistics()const noexcept{return statistics_;}
    bool retainLoadedCache() noexcept;
    bool flush() noexcept;
private:
    VkDevice device_=VK_NULL_HANDLE;
    VkPipelineCache cache_=VK_NULL_HANDLE;
    PipelineCacheStore store_;
    PipelineCacheLimits limits_;
    VulkanPipelineCacheStatistics statistics_;
};
} // namespace azurerender::rhi
