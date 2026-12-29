#pragma once

#include "PresentationBindings.hpp"

namespace azurerender::narrative {

class NarrativeService final : public ISceneService {
public:
    explicit NarrativeService(std::shared_ptr<const PresentationBindings>);
    nlohmann::json call(const SceneServiceCall&, const std::string& operation,
                        const nlohmann::json& request) override;
private:
    using Json = nlohmann::json;
    using Method = void(NarrativeService::*)(const SceneServiceCall&,const Json&);
    struct Playback {
        NarrativeExecutor player;
        std::unique_ptr<IStageAdapter> stage;
        std::unique_ptr<IPresentationSkin> skin;
    };
    std::shared_ptr<const PresentationBindings> bindings_;
    PresentationFrame frame_;
    std::unique_ptr<Playback> playback_;

    void open(const SceneServiceCall&, const Json&);
    void step(const SceneServiceCall&, const Json&);
    void save(const SceneServiceCall&, const Json&);
    void load(const SceneServiceCall&, const Json&);
};

} // namespace azurerender::narrative
