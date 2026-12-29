#pragma once

#include "StageRig.hpp"
#include "assets/Layered2DState.hpp"
#include <functional>

namespace azurerender::narrative {

// Existing authored presets are an optional base pose. New projects can use
// only logical stage cues. The runtime and editor use the same command path.
class Layered2DStageAdapter final : public IStageAdapter {
public:
    using Target = std::function<Layered2DState&()>;
    using Base = std::function<nlohmann::json(const std::string&,double)>;
    Layered2DStageAdapter(const nlohmann::json& bindings, std::shared_ptr<const Layered2DScene> scene,
                          Layered2DState& target, Base base = {});
    Layered2DStageAdapter(const nlohmann::json& bindings, std::shared_ptr<const Layered2DScene> scene,
                          Target target, Base base = {});
    void validate(const StageAction&) const override;
    void apply(const StageSample&) override;
    void apply(const StageSample&,nlohmann::json base);
    nlohmann::json rows(const StageSample&) const;
private:
    nlohmann::json compose(const StageSample&,nlohmann::json) const;
    StageRig rig_;
    std::shared_ptr<const Layered2DScene> scene_;
    Target target_;
    Base base_;
    float pixelsPerUnit_ = 1;
};

} // namespace azurerender::narrative
