#pragma once

#include <cstdlib>
#include <string_view>

namespace azurerender {
inline bool liveRenderReloadRequested() noexcept {
    static const bool enabled = [] {
        const char* flag = std::getenv("AZURERENDER_LIVE_RELOAD");
        return flag && *flag && std::string_view(flag) != "0";
    }();
    return enabled;
}
} // namespace azurerender
