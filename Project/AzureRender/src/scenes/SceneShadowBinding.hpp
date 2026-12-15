#pragma once
#include "render/RenderContext.hpp"
#include <stdexcept>

namespace azurerender {
// Descriptor bindings and cascade storage are fixed for a scene load.
struct SceneShadowBinding {
    VkImageView view;
    VkSampler sampler;
    std::uint32_t tileSize;
    std::uint32_t cascades;

    bool matches(const RenderContext& context) const noexcept {
        return view == context.shadowImageView && sampler == context.shadowSampler &&
               tileSize * 2u == context.shadowMapSize && cascades == context.shadowCascadeCount;
    }
    void requireCompatible(const RenderContext& context) const {
        if (!matches(context))
            throw std::invalid_argument("Main light shadow binding changed; reload the scene");
    }
};
} // namespace azurerender
