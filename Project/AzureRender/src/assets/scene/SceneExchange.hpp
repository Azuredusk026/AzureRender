#pragma once
#include "runtime/SceneDocument.hpp"
#include <functional>
#include <set>
#include <optional>
#include <nlohmann/json.hpp>
namespace azurerender {
// Immutable worker-produced proposal. All paths are resolved against the package.
// No database or editor mutation occurs while parsing.
struct SceneImportProposal {
    std::string sourceId;
    std::filesystem::path source;
    SceneDocument scene;
    std::map<std::string,nlohmann::json> components;
    std::map<std::filesystem::path,std::string> sourceFingerprints;
    std::optional<nlohmann::json> collisionImport;
    std::set<std::string> automaticMeshNodes;
    nlohmann::json diagnostics=nlohmann::json::array();
};
SceneImportProposal readSceneExchange(const std::filesystem::path& path,
    const std::function<bool()>& cancelled={}, bool validateModels=false);
struct CollisionModelReview {
    std::string fingerprint;
    bool rigid{};
};
using CollisionModelReviews=std::map<std::filesystem::path,CollisionModelReview>;
SceneImportProposal readCollisionExchange(const std::filesystem::path& path,CollisionModelReviews& reviews);
}
