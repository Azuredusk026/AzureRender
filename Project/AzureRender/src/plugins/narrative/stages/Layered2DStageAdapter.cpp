#include "Layered2DStageAdapter.hpp"
#include "runtime/Layered2DCommands.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace azurerender::narrative {
namespace {
using Json = nlohmann::json;
void shotRows(Json& rows, const Json& shot) {
    if (!shot.is_object()) throw std::invalid_argument("Expected a layered camera binding");
    for (const auto& field : shot.items())
        if (field.key() != "x" && field.key() != "y" && field.key() != "zoom")
            throw std::invalid_argument("Unsupported layered camera field " + field.key());
    rows.push_back(Json::array({"camera",shot.value("x",0.),shot.value("y",0.)}));
    rows.push_back(Json::array({"zoom",shot.value("zoom",1.)}));
}
} // namespace

Layered2DStageAdapter::Layered2DStageAdapter(const Json& bindings, std::shared_ptr<const Layered2DScene> scene,
                                             Layered2DState& target, Base base)
    : Layered2DStageAdapter(bindings,std::move(scene),[&target]() -> Layered2DState& { return target; },
                            std::move(base)) {}

Layered2DStageAdapter::Layered2DStageAdapter(const Json& bindings, std::shared_ptr<const Layered2DScene> scene,
                                             Target target, Base base)
    : rig_(bindings), scene_(std::move(scene)), target_(std::move(target)), base_(std::move(base)),
      pixelsPerUnit_(bindings.value("pixelsPerUnit",1.F)) {
    if (!scene_ || !target_ || !std::isfinite(pixelsPerUnit_) || pixelsPerUnit_ <= 0 || pixelsPerUnit_ > 10000)
        throw std::invalid_argument("Invalid layered stage or scale");
    for (const auto& [key,id] : rig_.targets())
        if (std::none_of(scene_->items.begin(),scene_->items.end(),[&](const auto& item){return item.id == id;}))
            throw std::invalid_argument("Missing layer " + id);
    for (const auto& [name,shot] : rig_.shots()) {
        auto rows = Json::array();
        shotRows(rows,shot);
        Layered2DState state;
        applyLayered2DCommands(*scene_,state,rows);
    }
}

void Layered2DStageAdapter::validate(const StageAction& action) const { rig_.validate(action); }

Json Layered2DStageAdapter::rows(const StageSample& frame) const {
    const auto pose = rig_.sample(frame);
    auto result = base_ ? base_(frame.node,frame.seconds) : Json::array({Json::array({"reset"})});
    if (!result.is_array() || result.empty()) throw std::invalid_argument("Expected a layered base pose");
    auto suffix = Json::array();
    // Frame, hit regions and transitions must remain at the end of a legacy batch.
    while (!result.empty()) {
        const auto& tag = result.back().at(0);
        if (tag!="frame" && tag!="time" && tag!="regions" && tag!="transition") break;
        suffix.push_back(std::move(result.back()));
        result.erase(result.end()-1);
    }
    if (!pose.shot.empty()) shotRows(result,rig_.shots().at(pose.shot));
    for (const auto& [name,part] : pose.targets)
        result.push_back(Json::array({"pose",name,part.offset[0]*pixelsPerUnit_,-part.offset[1]*pixelsPerUnit_,
                                      1,part.scale,0}));
    if (suffix.empty()) result.push_back(Json::array({"time",frame.seconds}));
    for (auto it=suffix.rbegin(); it!=suffix.rend(); ++it) result.push_back(*it);
    return result;
}

void Layered2DStageAdapter::apply(const StageSample& frame) {
    applyLayered2DCommands(*scene_,target_(),rows(frame));
}
} // namespace azurerender::narrative
