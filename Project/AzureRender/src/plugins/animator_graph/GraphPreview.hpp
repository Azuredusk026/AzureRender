#pragma once
#include "GraphEdits.hpp"
#include "runtime/AnimationStateMachine.hpp"
#include "assets/GltfLoader.hpp"
#include <memory>
#include <set>

namespace azurerender {
class EditorSession;
namespace animator_graph {
struct LayerClock {
    std::string state;
    double time = 0.;
    float blend = 1.F, weight = 1.F;
};

class GraphPreview final {
public:
    GraphPreview(const Json& data, const LoadedAsset* model);
    void setInputs(const Json&);
    void advance(double seconds, const LoadedAsset* model);
    void observePlay(EditorSession&, const std::string& node, const std::string& reference);
    const auto& clocks() const { return live ? playback_ : local_; }
    const auto& values() const { return values_; }
    const auto& pose() const { return pose_; }
    bool running = false, live = false;
private:
    void sample(const LoadedAsset*);
    float destinationWeight(std::size_t, const std::string&, const std::vector<AnimationClipSample>&) const;
    std::vector<std::map<std::string,std::set<unsigned>>> clips_;
    std::vector<bool> independentSpeed_;
    std::vector<AnimationStateMachine> machines_;
    std::vector<std::map<std::string,double>> rates_;
    std::vector<LayerClock> local_, playback_;
    Json values_ = Json::object();
    std::vector<std::array<float,16>> pose_;
};
}
}
