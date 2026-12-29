#include "StageRig.hpp"

#include <set>
#include <stdexcept>

namespace azurerender::narrative {
namespace {
using Json = nlohmann::json;
const Json& table(const Json& description, const std::string& id) {
    static const auto empty = Json::object();
    const auto& result = description.contains(id) ? description.at(id) : empty;
    if (!result.is_object() || result.size() > 256) throw std::invalid_argument("Invalid rig table: " + id);
    for (const auto& [name,value] : result.items())
        if (!gameplay::identifier(name)) throw std::invalid_argument("Invalid rig key: " + name);
    return result;
}
} // namespace

StageRig::StageRig(const Json& description) {
    if (!description.is_object() || !description.at("version").is_number_integer() || description.at("version") != 1)
        throw std::invalid_argument("Expected a version 1 stage binding");
    for (const auto& field : description.items()) {
        static const std::set<std::string> keys{"version","adapter","targets","shots","initialShot","motions",
                                                "skin","pixelsPerUnit"};
        if (!keys.count(field.key())) throw std::invalid_argument("Unknown stage field " + field.key());
    }
    std::set<std::string> bound;
    for (const auto& [name,value] : table(description,"targets").items()) {
        const auto id = value.get<std::string>();
        if (id.empty() || id.size() > 256 || id.find('\0') != id.npos || !bound.insert(id).second)
            throw std::invalid_argument("Invalid or duplicate stage target " + id);
        targets_.emplace(name,id);
    }
    for (const auto& [name,value] : table(description,"shots").items()) shots_.emplace(name,value);
    initialShot_ = description.value("initialShot","");
    if (!shots_.empty() || !initialShot_.empty())
        if (!shots_.count(initialShot_)) throw std::invalid_argument("Missing initial shot " + initialShot_);
    for (const auto& [name,value] : table(description,"motions").items()) motions_.emplace(name,StageMotion(value));
}

std::string StageRig::target(const StageAction& action) const {
    const auto key = action.parameters.at("target").get<std::string>();
    const auto found = targets_.find(key);
    if (found == targets_.end()) throw std::invalid_argument("Unbound stage target " + key);
    return found->second;
}

void StageRig::camera(const StageAction& action, double, std::size_t, RigSample& state) const {
    const auto shot = action.parameters.at("shot").get<std::string>();
    if (action.parameters.size() != 1 || !shots_.count(shot)) throw std::invalid_argument("Unknown shot " + shot);
    state.shot = shot;
}

void StageRig::transform(const StageAction& action, double, std::size_t, RigSample& state) const {
    if (action.parameters.contains("time")) throw std::invalid_argument("Time belongs to the cue");
    state.targets[target(action)] = RigPose::parse(action.parameters);
}

void StageRig::play(const StageAction& action, double seconds, std::size_t index, RigSample& state) const {
    const auto id = target(action);
    const auto key = action.parameters.at("motion").get<std::string>();
    const auto found = motions_.find(key);
    if (action.parameters.size() != 2 || found == motions_.end())
        throw std::invalid_argument("Unknown stage motion " + key);
    const auto& motion = found->second;
    const auto delta = motion.at(seconds-action.time);
    auto& pose = state.targets[id];
    for (std::size_t i = 0; i < pose.offset.size(); ++i) pose.offset[i] += delta.offset[i];
    pose.yaw += delta.yaw;
    pose.scale *= delta.scale;
    if (!motion.trigger().empty()) state.triggers.push_back({id,motion.trigger(),index});
}

StageRig::Reducer StageRig::resolve(const StageAction& action) {
    static const Methods methods{{"stage.camera",&StageRig::camera},{"stage.transform",&StageRig::transform},
                                 {"stage.play",&StageRig::play}};
    const auto handler = methods.find(action.handler);
    if (handler == methods.end()) throw std::invalid_argument("Unsupported stage method " + action.handler);
    return handler->second;
}

void StageRig::validate(const StageAction& action) const {
    RigSample sample;
    (this->*resolve(action))(action,action.time,0,sample);
}

RigSample StageRig::sample(const StageSample& frame) const {
    RigSample result;
    result.shot = initialShot_;
    std::size_t ordinal = 0;
    for (const auto& action : frame.actions)
        (this->*resolve(action))(action,frame.seconds,ordinal++,result);
    return result;
}
} // namespace azurerender::narrative
