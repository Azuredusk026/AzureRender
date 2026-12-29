#include "gameplay/SharedSystems.hpp"
#include "gameplay/SystemConfiguration.hpp"
#include "runtime/GameRuntime.hpp"
#include "render/features/ocean/OceanSurfaceSampler.hpp"
#include "scene/ShorelineComponent.hpp"
#include "scene/TransformEditing.hpp"
namespace azurerender::gameplay {
namespace {
class OceanBuoyancy final : public IRuntimeSystem {
    using Json = nlohmann::json;
    using Point = std::array<float,2>;
    struct Motion {
        ecs::Entity entity = ecs::kInvalidEntity;
        std::array<float,3> lastRotation{};
        float yaw = 0, pitch = 0, roll = 0;
        float heaveSpeed = 0, pitchSpeed = 0, rollSpeed = 0;
        float lastTargetHeight = 0;
        bool hasTargetHeight = false;
    };
    struct Body {
        std::string node;
        std::vector<Point> points;
        Point centroid{};
        float xx = 0, xz = 0, zz = 0, determinant = 0;
        float draft = .20F, stiffness = 31.F, linearDamping = 8.F;
        float angularStiffness = 18.F, angularDamping = 5.F;
        float slopeResponse = .35F;
        Motion motion;
    };
    struct HullSample {
        float atPivot = 0;
        float pitchTarget = 0;
        float rollTarget = 0;
    };
    static constexpr float radians = .01745329252F;

    static float number(const Json& config, const char* key, float fallback, float minimum, float maximum) {
        if (!config.contains(key)) return fallback;
        const float value = config.at(key).get<float>();
        if (!std::isfinite(value) || value < minimum || value > maximum)
            throw std::invalid_argument("Buoyancy parameter out of range: " + std::string(key));
        return value;
    }
    static Body loadBody(const Json& entry) {
        Body body;
        float radius = 1.1F;
        if (entry.is_string()) {
            body.node = entry.get<std::string>();
        } else {
            fields(entry,{"node","radiusMeters","draftMeters","stiffness","linearDamping","angularStiffness","angularDamping","slopeResponse","samplePoints"});
            body.node = text(entry,"node");
            radius = number(entry,"radiusMeters",radius,.05F,100.F);
            body.draft = number(entry,"draftMeters",body.draft,0,25.F);
            body.stiffness = number(entry,"stiffness",body.stiffness,1.F,200.F);
            body.linearDamping = number(entry,"linearDamping",body.linearDamping,0,60.F);
            body.angularStiffness = number(entry,"angularStiffness",body.angularStiffness,1.F,200.F);
            body.angularDamping = number(entry,"angularDamping",body.angularDamping,0,60.F);
            body.slopeResponse = number(entry,"slopeResponse",body.slopeResponse,.05F,1.5F);
            if (entry.contains("samplePoints")) {
                const auto& samples=entry.at("samplePoints");
                if (!samples.is_array() || samples.size()<3 || samples.size()>16)
                    throw std::invalid_argument("Buoyancy requires 3 to 16 sample points");
                for (const auto& point:samples) {
                    if (!point.is_array() || point.size()!=2)
                        throw std::invalid_argument("Buoyancy samples must be [x,z] pairs in metres");
                    const auto offset=point.get<Point>();
                    if (!std::isfinite(offset[0]) || !std::isfinite(offset[1]) ||
                        std::hypot(offset[0],offset[1])>100.F)
                        throw std::invalid_argument("Buoyancy sample is outside the supported hull extent");
                    body.points.push_back(offset);
                }
            }
        }
        if (body.node.empty()) throw std::invalid_argument("Buoyancy node cannot be empty");
        if (body.points.empty()) body.points={{0,0},{radius,0},{-radius,0},{0,radius},{0,-radius}};
        for (const auto& point:body.points) {
            body.centroid[0]+=point[0];
            body.centroid[1]+=point[1];
        }
        for (float& axis:body.centroid) axis/=static_cast<float>(body.points.size());
        for (const auto& point:body.points) {
            const float x=point[0]-body.centroid[0], z=point[1]-body.centroid[1];
            body.xx+=x*x;
            body.xz+=x*z;
            body.zz+=z*z;
        }
        body.determinant=body.xx*body.zz-body.xz*body.xz;
        if (body.determinant<=std::max(1e-8F,1e-4F*body.xx*body.zz))
            throw std::invalid_argument("Buoyancy samples must span a nondegenerate hull plane");
        return body;
    }
    // Backward Euler keeps the damped spring stable throughout the authored range.
    static void spring(float target,float stiffness,float damping,float dt,float& value,float& speed) {
        speed=(speed+dt*stiffness*(target-value))/(1.F+dt*damping+dt*dt*stiffness);
        value+=dt*speed;
    }
    static void springRelative(float target,float targetSpeed,float stiffness,float damping,float dt,float& value,float& speed) {
        speed=(speed+dt*(stiffness*(target-value)+damping*targetSpeed))/(1.F+dt*damping+dt*dt*stiffness);
        value+=dt*speed;
    }
    static void applyRotation(ecs::TransformComponent& pose,Motion& motion) {
        const auto tilt=internal::multiply(internal::rotationX(motion.pitch),internal::rotationZ(motion.roll));
        pose.rotation=scene::decomposeTrs(internal::multiply(internal::rotationY(motion.yaw),tilt)).rotation;
        motion.lastRotation=pose.rotation;
    }
    HullSample sampleHull(const Body& body,const ecs::TransformComponent& pose,float yaw,float waterLevel,float seconds) const {
        const float sinYaw=std::sin(yaw), cosYaw=std::cos(yaw);
        float sum=0, xHeight=0, zHeight=0;
        for(const auto& point:body.points){
            const float x=pose.translation[0]+cosYaw*point[0]+sinYaw*point[1];
            const float z=pose.translation[2]-sinYaw*point[0]+cosYaw*point[1];
            const float height=sampler_.sampleHeight(waterLevel,x,z,seconds);
            sum+=height;
            xHeight+=(point[0]-body.centroid[0])*height;
            zHeight+=(point[1]-body.centroid[1])*height;
        }
        // Fit the water plane in hull coordinates and evaluate it at the pivot.
        const float gradientX=(body.zz*xHeight-body.xz*zHeight)/body.determinant;
        const float gradientZ=(body.xx*zHeight-body.xz*xHeight)/body.determinant;
        const float atPivot=sum/static_cast<float>(body.points.size())-
                            gradientX*body.centroid[0]-gradientZ*body.centroid[1];
        return {
            atPivot,
            std::clamp(std::atan(gradientZ)*body.slopeResponse,-.45F,.45F),
            std::clamp(-std::atan2(gradientX,std::hypot(1.F,gradientZ))*body.slopeResponse,-.45F,.45F),
        };
    }
public:
    explicit OceanBuoyancy(const Json& config) {
        fields(config,{"surface","bodies"});surface_=text(config,"surface");
        const auto& descriptions=config.at("bodies");
        if (!descriptions.is_array() || descriptions.empty())
            throw std::invalid_argument("Buoyancy requires an array of floating bodies");
        std::set<std::string> names;
        for (const auto& description:descriptions) {
            auto body=loadBody(description);
            if (!names.insert(body.node).second) throw std::invalid_argument("Duplicate buoyancy body: " + body.node);
            bodies_.push_back(std::move(body));
        }
    }
    void initialize(RuntimeSystemContext& c) override {
        auto& world=c.runtime.world();
        const auto surfaceEntity = c.runtime.entity(surface_);
        const auto* surface = world.tryGet<OceanSurfaceComponent>(surfaceEntity);
        if(!surface||!surface->enabled){sceneChanged(c);return;}
        sampler_.configure(*surface, world.tryGet<ShorelineComponent>(surfaceEntity));
        for(auto& body:bodies_){
            const auto entity=c.runtime.entity(body.node);
            auto* pose=world.tryGet<ecs::TransformComponent>(entity);
            auto& motion=body.motion;
            if(!pose){motion={};continue;}
            motion={};
            motion.entity=entity;
            motion.yaw=pose->rotation[1]*radians;
            const auto hull=sampleHull(body,*pose,motion.yaw,surface->waterLevelMeters,0.F);
            const float targetHeight=hull.atPivot-body.draft;
            pose->translation[1]=targetHeight;
            motion.lastTargetHeight=targetHeight;
            motion.hasTargetHeight=true;
            motion.pitch=hull.pitchTarget;
            motion.roll=hull.rollTarget;
            applyRotation(*pose,motion);
        }
    }
    void sceneChanged(RuntimeSystemContext&) override {
        for (auto& body:bodies_) body.motion={};
    }
    void fixedStep(RuntimeSystemContext& c) override {
        auto& world=c.runtime.world();
        const auto surfaceEntity = c.runtime.entity(surface_);
        const auto* surface = world.tryGet<OceanSurfaceComponent>(surfaceEntity);
        if(!surface||!surface->enabled){sceneChanged(c);return;}
        sampler_.configure(*surface, world.tryGet<ShorelineComponent>(surfaceEntity));
        const float seconds=static_cast<float>((c.game.steps()+1)*c.fixedStep);
        const auto dt=static_cast<float>(c.fixedStep);
        for(auto& body:bodies_){
            const auto entity=c.runtime.entity(body.node);
            auto* pose=world.tryGet<ecs::TransformComponent>(entity);
            auto& motion=body.motion;
            if(!pose){motion={};continue;}
            if(motion.entity!=entity || motion.lastRotation!=pose->rotation){
                motion={};
                motion.entity=entity;
                motion.yaw=pose->rotation[1]*radians;
                motion.pitch=pose->rotation[0]*radians;
                motion.roll=pose->rotation[2]*radians;
            }
            const auto hull=sampleHull(body,*pose,motion.yaw,surface->waterLevelMeters,seconds);
            const float targetHeight=hull.atPivot-body.draft;
            if(!motion.hasTargetHeight){
                motion.lastTargetHeight=targetHeight;
                motion.hasTargetHeight=true;
            }
            const float deltaTarget=targetHeight-motion.lastTargetHeight;
            motion.lastTargetHeight=targetHeight;
            const float waterVelocity=(dt>0.F && std::abs(deltaTarget)<.25F)?(deltaTarget/dt):0.F;
            springRelative(targetHeight,waterVelocity,body.stiffness,body.linearDamping,dt,pose->translation[1],motion.heaveSpeed);
            spring(hull.pitchTarget,body.angularStiffness,body.angularDamping,dt,motion.pitch,motion.pitchSpeed);
            spring(hull.rollTarget,body.angularStiffness,body.angularDamping,dt,motion.roll,motion.rollSpeed);
            applyRotation(*pose,motion);
        }
    }
private:
    std::string surface_;
    std::vector<Body> bodies_;
    ocean::OceanSurfaceSampler sampler_;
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
    registry.add("surface-traversal",surfaceTraversalSystem);
    registry.add("ocean-buoyancy",[](const auto& config){return std::make_unique<OceanBuoyancy>(config);});
    registry.add("tether",tetherSystem);
    registry.add("physics",[](const auto& config) { fields(config,{});return std::make_unique<PhysicsSystem>(); });
    registry.add("locomotion",locomotionSystem);
    registry.add("camera",cameraFollowSystem);
    registry.add("viewport-pointer",viewportPointerSystem);
    registry.add("interaction",[](const auto& config) { return std::make_unique<InteractionSystem>(config); });
}
}
