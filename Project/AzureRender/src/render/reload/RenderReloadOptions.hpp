#pragma once

#include <cstdlib>
#include <string_view>

namespace azurerender {
// A level upload callback constructs view contexts on its calling thread.
// Only views created for a reload inherit background pipeline preparation.
// The worker receives a copy of the flag and never reads this scope.
class ReloadPreparationScope final {
public:
    ReloadPreparationScope() noexcept { ++depth_; }
    ~ReloadPreparationScope() { --depth_; }
    ReloadPreparationScope(const ReloadPreparationScope&) = delete;
    ReloadPreparationScope& operator=(const ReloadPreparationScope&) = delete;
    static bool active() noexcept { return depth_ != 0; }

private:
    inline static thread_local unsigned depth_ = 0;
};

inline bool liveRenderReloadRequested() noexcept {
    static const bool enabled = [] {
        const char* flag = std::getenv("AZURERENDER_LIVE_RELOAD");
        return flag && *flag && std::string_view(flag) != "0";
    }();
    return enabled;
}
} // namespace azurerender
