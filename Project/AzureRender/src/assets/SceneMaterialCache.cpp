#include "assets/SceneMaterialCache.hpp"

#include "assets/AssetDecodeBatch.hpp"
#include "assets/MaterialPixelStorage.hpp"

#include <algorithm>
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
    if (!SceneMaterialCache::canDecodeIndependently(document)) return {};
    if (document.typeId == "azure.profile") attachProfileNodeTable(document, *job.mesh);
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
    if (jobs.size() < 3) return 0;
    // Limit both simultaneous decodes and unmerged pixel payloads. A long
    // profile need not hold up the next independent slot in the same batch.
    const auto workers = detail::decodeConcurrency(8);
    const auto batch = workers * 4;
    std::size_t decoded = 0;
    for (std::size_t first = 0; first < jobs.size(); first += batch) {
        const auto count = std::min(batch, jobs.size() - first);
        std::vector<std::optional<AssetMaterial>> results(count);
        detail::decodeAssetBatch(count, workers, [&](std::size_t i) {
            try {
                results[i] = readProfile(jobs[first + i]);
            } catch (const std::exception&) {
                // Serial application retries with source-slot diagnostics.
            }
        });
        for (std::size_t i = 0; i < count; ++i) {
            if (!results[i]) continue;
            prepareMaterialPixels(*results[i], cache.pixels);
            cache.profiles.emplace(std::move(jobs[first + i].key), std::move(*results[i]));
            ++decoded;
        }
    }
    return decoded;
}
} // namespace azurerender
