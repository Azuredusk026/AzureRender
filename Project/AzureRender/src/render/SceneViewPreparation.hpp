#pragma once

#include "assets/SceneMaterialCache.hpp"
#include "render/SampledTextureCache.hpp"

#include <stdexcept>

namespace azurerender {

// The host attaches this scope to the construction of views of one scene.
// Acquisition is serialized on the loading thread. Renderers retain the
// device cache through the retirement of all their GPU work.
class SceneViewPreparation final {
public:
    ~SceneViewPreparation() {
        if (textures_) textures_->seal();
    }
    SceneViewPreparation() = default;
    SceneViewPreparation(const SceneViewPreparation&) = delete;
    SceneViewPreparation& operator=(const SceneViewPreparation&) = delete;

    SceneMaterialCache& materials() noexcept { return materials_; }

    std::shared_ptr<SampledTextureCache> textures(rhi::IGpuAllocator& allocator, rhi::IRhi& device) {
        if (!textures_) {
            textures_ = std::make_shared<SampledTextureCache>(allocator, device);
            allocator_ = &allocator;
            device_ = &device;
        } else if (allocator_ != &allocator || device_ != &device) {
            throw std::logic_error("Scene views must share one device texture cache");
        }
        return textures_;
    }

private:
    ImmutableBytePool pixels_;
    SceneMaterialCache materials_{pixels_};
    rhi::IGpuAllocator* allocator_ = nullptr;
    rhi::IRhi* device_ = nullptr;
    std::shared_ptr<SampledTextureCache> textures_;
};

} // namespace azurerender
