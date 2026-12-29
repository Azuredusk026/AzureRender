#pragma once

#include "narrative/Stage.hpp"
#include <array>

namespace azurerender::narrative {

struct RigPose {
    std::array<float,3> offset{};
    float yaw = 0, scale = 1;
    static RigPose parse(const nlohmann::json& fields);
};

class StageMotion final {
public:
    explicit StageMotion(const nlohmann::json& value);
    RigPose at(double seconds) const;
    const auto& trigger() const noexcept { return trigger_; }
private:
    struct Key { double time; RigPose pose; };
    std::vector<Key> keys_;
    std::string trigger_;
};

struct RigSample {
    struct Trigger { std::string target, name; std::size_t key; };
    std::string shot;
    std::map<std::string,RigPose> targets;
    std::vector<Trigger> triggers;
};

// The reducer works in logical stage units. Each backend resolves the names
// in the returned pose against its own explicitly bound targets and shots.
class StageRig final {
public:
    explicit StageRig(const nlohmann::json& description);
    void validate(const StageAction&) const;
    RigSample sample(const StageSample&) const;
    const auto& targets() const noexcept { return targets_; }
    const auto& shots() const noexcept { return shots_; }
private:
    using Reducer = void(StageRig::*)(const StageAction&, double, std::size_t, RigSample&) const;
    using Methods = std::map<std::string,Reducer>;
    std::map<std::string,std::string> targets_;
    std::map<std::string,nlohmann::json> shots_;
    std::map<std::string,StageMotion> motions_;
    std::string initialShot_;
    std::string target(const StageAction&) const;
    void camera(const StageAction&,double,std::size_t,RigSample&) const;
    void transform(const StageAction&,double,std::size_t,RigSample&) const;
    void play(const StageAction&,double,std::size_t,RigSample&) const;
    static Reducer resolve(const StageAction&);
};

} // namespace azurerender::narrative
