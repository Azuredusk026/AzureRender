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
    // Full replacements own their inputs. A parameter patch inherits pixels and
    // features from the source slot, which are not part of the binding key.
    static bool canDecodeIndependently(const MaterialData& document) {
        return !document.parameterOverride
            && (document.typeId == "azure.profile" || document.typeId == "azure.pbr");
    }
    using Key = std::tuple<std::string, std::string, std::map<std::string, std::string>>;
    ImmutableBytePool& pixels;
    std::map<Key, AssetMaterial> profiles;
    std::size_t hits = 0;
};
bool isReusableMaterialProfile(const AssetMaterial&);
void attachProfileNodeTable(MaterialData&, const LoadedAsset&);
using PreparedSceneMeshes = std::map<std::string, std::shared_ptr<const LoadedAsset>>;
std::size_t predecodeMaterialProfiles(
    SceneMaterialCache&, const std::vector<std::string>& meshPaths,
    const std::vector<std::map<std::string, MaterialBinding>>& bindings,
    const PreparedSceneMeshes&);
void applyMaterialBindings(LoadedAsset&, const std::map<std::string, MaterialBinding>&, SceneMaterialCache*);
}
