#pragma once

#include "render/RenderPipelineSelection.hpp"
#include "render/RenderGraphBlackboard.hpp"

#include <algorithm>
#include <string_view>

namespace azurerender {

// Stable feature IDs are independent of the concrete renderer registered for
// a camera. A profile may also select a subset for a capture or debug view.
struct RendererProfile {
    std::string id;
    std::vector<std::string> features;

    bool enables(std::string_view name) const noexcept {
        return std::find(features.begin(), features.end(), name) != features.end();
    }
    bool depthOnly() const noexcept { return enables("depth-only"); }
    void validate() const;
    static const RendererProfile& named(std::string_view id);
    static const RendererProfile& select(std::string_view renderer, bool layered = false);
};

inline constexpr RenderGraphKey<RendererProfile> kRendererProfile{"azure.view.profile"};
} // namespace azurerender
