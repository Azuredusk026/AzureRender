#pragma once

#include <stdexcept>
#include <string>
#include <unordered_set>
#include <vector>

namespace azurerender {
struct RenderPipelineSelection {
    std::string pipelineId;
    std::vector<std::string> featureIds;

    bool operator==(const RenderPipelineSelection& other) const {
        return pipelineId == other.pipelineId && featureIds == other.featureIds;
    }
    bool operator!=(const RenderPipelineSelection& other) const { return !(*this == other); }

    void validate() const {
        if (pipelineId.empty()) throw std::invalid_argument("Empty render pipeline ID");
        std::unordered_set<std::string> unique;
        for (const auto& id : featureIds)
            if (id.empty() || !unique.insert(id).second)
                throw std::invalid_argument("Empty or duplicate render feature ID: " + id);
    }
};
}
