#include "gameplay/SharedSystems.hpp"
#include "gameplay/SystemConfiguration.hpp"
#include "runtime/GameRuntime.hpp"
#include "runtime/physics/MovementBlackboard.hpp"
namespace azurerender::gameplay {
namespace {
class CameraFollow final: public IRuntimeSystem {
    bool orbit_=false;
    float slopeLimit_=0;
    std::array<float,3> target_{};
    game::ThirdPersonCamera settings_;
public:
    explicit CameraFollow(const nlohmann::json& config) {
        fields(config,{"mode","target","slopePitchLimit"});
        const auto mode=config.value("mode",std::string("follow"));
        if(mode!="follow"&&mode!="orbit")throw std::invalid_argument("Unknown camera mode");
        orbit_=mode=="orbit";
        slopeLimit_=config.value("slopePitchLimit",0.F);
        if (!std::isfinite(slopeLimit_) || slopeLimit_<0 || slopeLimit_>45 ||
            (orbit_ && config.contains("slopePitchLimit")))
            throw std::invalid_argument("slopePitchLimit requires follow mode and a limit in [0,45] degrees");
        if(config.contains("target"))target_=config.at("target").get<std::array<float,3>>();
        for(float value:target_)if(!std::isfinite(value))throw std::invalid_argument("Invalid camera target");
        if(!orbit_&&config.contains("target"))throw std::invalid_argument("Follow camera target belongs to its component");
    }
    void sceneChanged(RuntimeSystemContext& c) override {
        c.game.deactivateCamera();
        if(orbit_) { c.game.activateCamera(settings_,target_);return; }
        // Stable node identity determines which configured camera owns the view.
        std::string selected;
        ecs::Entity actor=ecs::kInvalidEntity;
        std::array<float,3> anchor{};
        c.runtime.world().each<game::ThirdPersonCamera>([&](auto entity,const auto& settings) {
            const auto node=c.runtime.nodeId(entity);const auto target=c.runtime.entity(settings.target);
            const auto* transform=c.runtime.world().tryGet<ecs::TransformComponent>(target);
            if(transform && !node.empty() && (selected.empty()||node<selected)) {
                selected=node;settings_=settings;actor=target;anchor=transform->translation;
            }
        });
        if(actor!=ecs::kInvalidEntity)c.game.activateFollowCamera(settings_,anchor,actor);
    }
    void fixedStep(RuntimeSystemContext& c) override {
        if(orbit_) { c.game.updateCamera(target_,c.fixedStep);return; }
        if(!c.game.hasCamera())return;
        const auto target=c.runtime.entity(settings_.target);
        const auto* transform=c.runtime.world().tryGet<ecs::TransformComponent>(target);
        if(!transform) { c.game.deactivateCamera();return; }
        if (slopeLimit_>0) {
            const auto* sample=c.runtime.world().tryGet<game::MovementBlackboard>(target);
            const auto normal=sample && sample->grounded ? sample->groundNormal : std::array<float,3>{0,1,0};
            c.game.camera().followSlope(normal,slopeLimit_,static_cast<float>(c.fixedStep));
        }
        c.game.updateCamera(transform->translation,c.fixedStep,target);
    }
};
}
std::unique_ptr<IRuntimeSystem> cameraFollowSystem(const nlohmann::json& config) { return std::make_unique<CameraFollow>(config); }
}
