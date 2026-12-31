#pragma once

#include <string>

struct LoadedAsset;

namespace azurerender::capture {
// Own both outputs. No pointers back into the renderer escape inventory construction.
struct CaptureMaterials {
    std::string stateKey;
    std::string inventory;
    bool hasToon = false;

    static CaptureMaterials collect(const LoadedAsset* asset);
};
} // namespace azurerender::capture
