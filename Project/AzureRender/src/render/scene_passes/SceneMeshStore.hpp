#pragma once

#include "rhi/IGpuAllocator.hpp"
#include <cstddef>
#include <functional>
#include <vector>

struct LoadedAsset;

namespace azurerender {

// Uploads are serialized in ResourceLayout order. The allocator and transfer
// service outlive this store. A transfer must complete before it returns.
class SceneMeshStore final {
public:
    using CopyBuffer = std::function<void(const rhi::GpuBuffer&, const rhi::GpuBuffer&, VkDeviceSize)>;
    struct Streams {
        rhi::GpuBuffer vertices{}, indices{}, colors{};
    };

    SceneMeshStore(rhi::IGpuAllocator& allocator, CopyBuffer copy, std::size_t expectedMeshes);
    ~SceneMeshStore() { retireAll(); }
    SceneMeshStore(const SceneMeshStore&) = delete;
    SceneMeshStore& operator=(const SceneMeshStore&) = delete;

    void upload(std::size_t key, const LoadedAsset& mesh);
    // Retire all submissions and recording snapshots before clear().
    void clear();
    [[nodiscard]] bool empty() const noexcept { return meshes_.empty(); }
    [[nodiscard]] const Streams& at(std::size_t key) const { return meshes_.at(key); }
    [[nodiscard]] VkBuffer colors(std::size_t key) const {
        const auto buffer = at(key).colors.buffer;
        return buffer ? buffer : white_.buffer;
    }
    [[nodiscard]] VkBuffer white() const noexcept { return white_.buffer; }

private:
    rhi::GpuBuffer transfer(const void* data, VkDeviceSize size, VkBufferUsageFlags usage,
                            const LoadedAsset* vertexSource = nullptr);
    void retire(Streams& streams) noexcept;
    rhi::IGpuAllocator& allocator_;
    CopyBuffer copy_;
    std::vector<Streams> meshes_;
    rhi::GpuBuffer white_{};
    void retireAll() noexcept;
    std::size_t expectedMeshes_;
    bool uploading_ = false;
};
} // namespace azurerender
