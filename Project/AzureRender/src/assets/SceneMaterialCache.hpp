#pragma once
#include "assets/MaterialData.hpp"
#include "foundation/ImmutableBytes.hpp"
#include <tuple>

namespace azurerender {
// One scene preparation owns all bindings and their resolved texture paths.
// Matching views can share it until they finish initialization. The host
// serializes lookups and drops the entries when the candidate is retired.
struct SceneMaterialCache {
    explicit SceneMaterialCache(ImmutableBytePool& storage) : pixels(storage) {}
    using Key = std::tuple<std::string, std::string, std::map<std::string, std::string>>;
    ImmutableBytePool& pixels;
    std::map<Key, AssetMaterial> profiles;
    std::size_t hits = 0;
};
struct SceneMaterialPreparation {
    ImmutableBytePool pixels;
    SceneMaterialCache cache{pixels};
};
void applyMaterialBindings(LoadedAsset&, const std::map<std::string, MaterialBinding>&, SceneMaterialCache*);
}
