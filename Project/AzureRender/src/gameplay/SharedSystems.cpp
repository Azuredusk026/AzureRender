#include "gameplay/SharedSystems.hpp"
#include "gameplay/SystemConfiguration.hpp"
#include "runtime/GameRuntime.hpp"
#include "render/features/ocean/GerstnerSurface.hpp"
namespace azurerender::gameplay {
namespace {
class OceanBuoyancy final : public IRuntimeSystem {
public:
    explicit OceanBuoyancy(const nlohmann::json& config) {
        fields(config,{"surface","bodies"});surface_=text(config,"surface");
        bodies_=config.at("bodies").get<std::vector<std::string>>();
        if(bodies_.empty())throw std::invalid_argument("Buoyancy requires at least one floating body");
    }
    void fixedStep(RuntimeSystemContext& c) override {
        auto& world=c.runtime.world();
        const auto* surface=world.tryGet<OceanSurfaceComponent>(c.runtime.entity(surface_));
        if(!surface||!surface->enabled)return;
        const auto waves=ocean::makeGerstnerWaves(*surface);
        const float seconds=static_cast<float>((c.game.steps()+1)*c.fixedStep);
        for(const auto& id:bodies_){
            auto* pose=world.tryGet<ecs::TransformComponent>(c.runtime.entity(id));
            if(!pose)continue;
            const auto sample=ocean::sampleOceanHeightAndNormal(waves,surface->waterLevelMeters,
                pose->translation[0],pose->translation[2],seconds);
            pose->translation[1]=sample.height;
            const float yaw=pose->rotation[1]*.01745329252F;
            const auto& n=sample.normal;
            const float localX=n[0]*std::cos(yaw)-n[2]*std::sin(yaw);
            const float localZ=n[0]*std::sin(yaw)+n[2]*std::cos(yaw);
            pose->rotation[0]=std::atan2(localZ,n[1])*57.2957795F;
            pose->rotation[2]=-std::asin(std::clamp(localX,-1.F,1.F))*57.2957795F;
        }
    }
private:
    std::string surface_;
    std::vector<std::string> bodies_;
};
class PhysicsSystem final: public IRuntimeSystem {
public:
    void fixedStep(RuntimeSystemContext& c) override { c.game.physicsEvents(c.physics.step(c.runtime,static_cast<float>(c.fixedStep),c.game.motions())); }
};
class InteractionSystem final: public IRuntimeSystem {
    std::string actor_,action_;
public:
    explicit InteractionSystem(const nlohmann::json& config) {
        fields(config,{"actor","action"});actor_=config.value("actor",std::string{});action_=text(config,"action");
    }
    void initialize(RuntimeSystemContext& c) override {
        if(!c.input.hasAction(action_))throw std::invalid_argument("Unbound interaction action: " + action_);
    }
    void fixedStep(RuntimeSystemContext& c) override {
        auto actor=c.runtime.entity(actor_);
        if(actor_.empty()) {
            std::string selected;
            c.runtime.world().each<game::Character>([&](auto entity,const auto& settings) {
                const auto node=c.runtime.nodeId(entity);
                if(settings.controlled&&!node.empty()&&(selected.empty()||node<selected)) { actor=entity;selected=node; }
            });
        }
        c.game.selectInteraction(actor,action_);
    }
};
}
void registerSharedSystems(SystemRegistry& registry) {
    registry.add("character-movement",characterMovementSystem);
    registry.add("ocean-buoyancy",[](const auto& config){return std::make_unique<OceanBuoyancy>(config);});
    registry.add("physics",[](const auto& config) { fields(config,{});return std::make_unique<PhysicsSystem>(); });
    registry.add("locomotion",locomotionSystem);
    registry.add("camera",cameraFollowSystem);
    registry.add("interaction",[](const auto& config) { return std::make_unique<InteractionSystem>(config); });
}
}
