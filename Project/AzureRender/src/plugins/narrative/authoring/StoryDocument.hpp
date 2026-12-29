#pragma once

#include "StoryStage.hpp"
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace azurerender::narrative { class NarrativeCommandRegistry; }
namespace azurerender::story {

// Immutable, validated document. The JSON stays in authored form. Derived
// indices are per-document and never written into the project data table.
class StoryDocument final {
public:
    using Json = nlohmann::json;
    struct Node {
        std::string id;
        double duration = 0; // Scrubbing extent, including text and the last key.
        std::string chapter, fragment;
    };

    using Catalog = std::shared_ptr<const narrative::NarrativeCommandRegistry>;
    explicit StoryDocument(Json value, StoryStage stage = programProjection, Catalog catalog = {});
    const IStoryProjection& projection() const { return *projection_; }
    double textEnd(const std::string& id) const { return textEnds_.at(index(id)); }
    const Catalog& catalog() const noexcept { return catalog_; }
    const Json& value() const noexcept { return value_; }
    const std::vector<Node>& nodes() const noexcept { return nodes_; }
    const Json& node(const std::string& id) const;
    std::size_t index(const std::string& id) const;
    bool contains(const std::string& id) const { return index_.count(id) != 0; }
    std::string speaker(const Json& line) const;
    Json sample(const std::string& id, double seconds) const;
    Json sampleFrom(const std::string& id, double seconds, const std::string& origin, double originTime,
                    const Json& effect) const;
    std::string encode() const;

private:
    Json value_;
    Catalog catalog_;
    std::vector<Node> nodes_;
    std::vector<double> textEnds_; // Source order, independent of outline order.
    std::map<std::string, std::size_t> index_;
    std::shared_ptr<const IStoryProjection> projection_;
};

} // namespace azurerender::story
