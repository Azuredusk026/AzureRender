#include "assets/SceneMaterialCache.hpp"

#include "assets/MaterialPixelStorage.hpp"

#include <algorithm>
#include <future>
#include <optional>
#include <set>

namespace azurerender {

bool isReusableMaterialProfile(const AssetMaterial& material) {
    return !material.faceSdf.present && !material.projectedHairRamp.frame.present
        && !material.eyeSurface.mainRampFrame.present && material.nprDiffuse.rimOrigin.nodeName.empty();
}

void attachProfileNodeTable(MaterialData& document, const LoadedAsset& mesh) {
    document.authoringGraph = nullptr;
    document.surface["nodes"] = nlohmann::json::array();
    for (const auto& node : mesh.nodes)
        document.surface["nodes"].push_back({{"name", node.name}});
}

namespace {
struct DecodeJob {
    SceneMaterialCache::Key key;
    const MaterialBinding* binding;
    const LoadedAsset* mesh;
};

std::optional<AssetMaterial> readProfile(const DecodeJob& job) {
    const auto& binding = *job.binding;
    auto document = MaterialData::load(std::filesystem::u8path(binding.path));
    if (document.typeId != "azure.profile" || document.parameterOverride) return {};
    attachProfileNodeTable(document, *job.mesh);
    auto result = document.interpret([&](const std::string& uuid) {
        return std::filesystem::u8path(binding.textures.at(uuid));
    });
    if (!isReusableMaterialProfile(result)) return {};
    ImmutableBytePool pixels;
    prepareMaterialPixels(result, pixels);
    return result;
}
} // namespace

std::size_t predecodeMaterialProfiles(
    SceneMaterialCache& cache, const std::vector<std::string>& meshPaths,
    const std::vector<std::map<std::string, MaterialBinding>>& bindings,
    const PreparedSceneMeshes& meshes) {
    std::vector<DecodeJob> jobs;
    std::set<SceneMaterialCache::Key> seen;
    for (std::size_t i = 0; i < meshPaths.size(); ++i) {
        const auto mesh = meshes.find(meshPaths[i]);
        if (mesh == meshes.end()) continue;
        for (const auto& [slot, binding] : bindings.at(i)) {
            (void)slot;
            SceneMaterialCache::Key key{binding.path, binding.fingerprint, binding.textures};
            if (!cache.profiles.count(key) && seen.insert(key).second)
                jobs.push_back({std::move(key), &binding, mesh->second.get()});
        }
    }
    constexpr std::size_t concurrentProfiles = 3;
    if (jobs.size() < concurrentProfiles) return 0;
    std::size_t decoded = 0;
    for (std::size_t first = 0; first < jobs.size(); first += concurrentProfiles) {
        const auto end = std::min(first + concurrentProfiles, jobs.size());
        std::vector<std::future<std::optional<AssetMaterial>>> pending;
        for (std::size_t i = first; i < end; ++i) {
            pending.push_back(std::async(std::launch::async, [&jobs, i] {
                try {
                    return readProfile(jobs[i]);
                } catch (const std::exception&) {
                    // Serial application provides the source-slot diagnostics.
                    return std::optional<AssetMaterial>{};
                }
            }));
        }
        for (auto i = first; i < end; ++i) {
            if (auto material = pending[i - first].get()) {
                prepareMaterialPixels(*material, cache.pixels);
                cache.profiles.emplace(std::move(jobs[i].key), std::move(*material));
                ++decoded;
            }
        }
    }
    return decoded;
}
} // namespace azurerender
