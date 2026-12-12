#pragma once
#include "assets/MaterialData.hpp"
#include "foundation/ImmutableBytes.hpp"
#include <tuple>

namespace azurerender {
// One scene snapshot owns all bindings and their resolved texture paths.
// Drop the entries before loading a new snapshot, including on hot reload.
struct SceneMaterialCache {
    explicit SceneMaterialCache(ImmutableBytePool& storage) : pixels(storage) {}
    using Key = std::tuple<std::string, std::string, std::map<std::string, std::string>>;
    ImmutableBytePool& pixels;
    std::map<Key, AssetMaterial> profiles;
    std::size_t hits = 0;
};
void applyMaterialBindings(LoadedAsset&, const std::map<std::string, MaterialBinding>&, SceneMaterialCache*);
}
