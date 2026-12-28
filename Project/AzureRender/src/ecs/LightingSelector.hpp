#pragma once

namespace azurerender::ecs {

// One integer drives an atomic switch of all frame-owned lighting channels.
struct LightingSelector {
    static constexpr const char* kTypeId = "azure.lighting-selector";
    static constexpr int kMaxEntries = 32;
    int index = 0;
};

} // namespace azurerender::ecs
