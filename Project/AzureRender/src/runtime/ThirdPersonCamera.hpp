#pragma once
#include "render/LinearMath.hpp"
#include "runtime/GameComponents.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <stdexcept>
namespace azurerender {
class ThirdPersonCamera {
public:
    using Vector = std::array<float,3>;
    using Sweep = std::function<float(Vector,Vector,float)>;
    void reset(Vector target, const game::ThirdPersonCamera& settings) {
        validate(settings); target_ = actorAnchor_ = target; target_[1] += settings.targetHeight;
        yaw_ = 0; pitch_ = std::clamp(15.0F,settings.minimumPitch,settings.maximumPitch);
        sampledOrbit_ = {yaw_,pitch_};
        previousOrbitStep_ = {};
        previousTargetStep_ = {};
        sweptPose_ = false;
        shoulder_=settings.shoulder;
        fovIncrease_=0;
        distance_ = actual_ = settings.distance; ready_ = true; place(settings);
    }
    void orbit(float x, float y, const game::ThirdPersonCamera& settings) {
        validate(settings);
        yaw_ = std::remainder(yaw_ + x*settings.sensitivity,360.0F);
        pitch_ = std::clamp(pitch_ + y*settings.sensitivity,settings.minimumPitch,settings.maximumPitch);
    }
    void zoom(float amount, const game::ThirdPersonCamera& settings) {
        validate(settings); distance_ = std::clamp(distance_-amount*.5F,settings.minimumDistance,settings.maximumDistance);
    }
    void update(Vector target, const game::ThirdPersonCamera& settings, float dt, const Sweep& sweep,
                const game::Character* followActor = nullptr, float sprintFraction = 0) {
        using namespace internal;
        validate(settings); if (!std::isfinite(dt)||dt<0) throw std::invalid_argument("Invalid camera delta");
        if (!ready_) reset(target,settings);
        const auto previousEye=position_;
        const auto previousTarget=target_;
        const auto previousActorAnchor=actorAnchor_;
        actorAnchor_=target;
        const float previousDistance=actual_;
        const auto damp = [&](float rate) { return 1-std::exp(-(rate>0?rate:settings.response)*dt); };
        // Reproject the previous lateral offset when the orbit turns. Feeding the
        // collision-limited boom back here makes grazing contacts oscillate.
        if (settings.shoulderResponse>0) {
            const float yawDelta=std::remainder(yaw_-sampledOrbit_[0],360.F)*.017453292519943295F;
            shoulder_*=std::max(0.F,std::cos(yawDelta));
            shoulder_+=(settings.shoulder-shoulder_)*damp(settings.shoulderResponse);
        } else shoulder_=settings.shoulder;
        fovIncrease_ += (settings.sprintFov*std::clamp(sprintFraction,0.F,1.F)-fovIncrease_)
                        *damp(settings.fovResponse);
        const float response=1-std::exp(-settings.response*dt); target[1]+=settings.targetHeight;
        for(unsigned i=0;i<3;++i)target_[i]+=(target[i]-target_[i])*response;
        const auto offset=direction(settings);
        const auto clearBoom = [&](const Vector& origin,const Vector& ray) {
            const float fraction=std::clamp(sweep(origin,ray,settings.collisionRadius),0.0F,1.0F);
            return fraction>=1.F && settings.recoveryResponse>0 ? distance_ :
                std::max(.05F,distance_*fraction-.03F);
        };
        constexpr float contactSpeed=36.F;
        const std::array<float,2> orbitStep{
            std::remainder(yaw_-sampledOrbit_[0],360.F), pitch_-sampledOrbit_[1]};
        const float angularStep=std::hypot(orbitStep[0],orbitStep[1]);
        const float stepChange=std::hypot(orbitStep[0]-previousOrbitStep_[0],
                                         orbitStep[1]-previousOrbitStep_[1]);
        sampledOrbit_={yaw_,pitch_};
        previousOrbitStep_=orbitStep;
        float allowed=clearBoom(target_,offset);
        // Reserve contact travel for contracting the boom during steady motion.
        constexpr float radiansPerDegree=.017453292519943295F;
        const float contactTravel=contactSpeed*dt;
        const bool predictOrbit=angularStep>.001F && stepChange<=angularStep*.25F &&
            angularStep*radiansPerDegree*vectorLength(offset)<=contactTravel*.5F;
        const auto targetStep=subtract(target_,previousTarget);
        const float targetTravel=vectorLength(targetStep);
        constexpr unsigned predictionSteps=6;
        const bool steadyTravel=targetTravel>.001F && targetTravel<=contactTravel*.5F &&
            vectorLength(subtract(targetStep,previousTargetStep_))<=targetTravel*.25F;
        previousTargetStep_=targetStep;
        // The widened sweep encloses the predicted parallel rays during translation alone.
        const bool predictTranslation=steadyTravel && (predictOrbit ||
            (angularStep<=.001F && sweep(target_,offset,settings.collisionRadius+targetTravel*predictionSteps)<.9999F));
        if (predictOrbit || predictTranslation) {
            for (unsigned step=1; step<=predictionSteps; ++step) {
                const float horizon=static_cast<float>(step);
                const float futurePitch=std::clamp(pitch_+orbitStep[1]*horizon,
                                                   settings.minimumPitch,settings.maximumPitch);
                const auto ray=predictOrbit ? direction(settings,yaw_+orbitStep[0]*horizon,futurePitch) : offset;
                const auto origin=predictTranslation ? addVectors(target_,scaleVector(targetStep,horizon)) : target_;
                allowed=std::min(allowed,clearBoom(origin,ray)+contactTravel*.7F*horizon);
            }
        }
        actual_=allowed<actual_?allowed:actual_+(allowed-actual_)*damp(settings.recoveryResponse);
        place(settings);
        const bool firstPose=!sweptPose_;
        sweptPose_=true;
        if (firstPose && !followActor) return;
        const auto clear = [&](const Vector& from,const Vector& to) {
            const auto travel=subtract(to,from);
            return dot(travel,travel)<1e-8F || sweep(from,travel,settings.collisionRadius)>=.9999F;
        };
        const auto boundedTravel = [&](const Vector& goal,float speed) {
            const auto travel=subtract(goal,previousEye);
            const float length=vectorLength(travel);
            const float maximum=speed*dt;
            return length<=maximum ? goal : addVectors(previousEye,scaleVector(travel,maximum/length));
        };
        const auto reachable = [&](const Vector& point) {
            return (firstPose || clear(previousEye,point)) && clear(target_,point);
        };
        const bool previousEyeVisible=clear(target_,previousEye);
        const bool occluded=allowed<distance_-.1F;
        if (!firstPose && previousEyeVisible && (previousDistance<distance_-.1F || occluded)) {
            const float speed=occluded ? contactSpeed : std::clamp(.85F*settings.response*distance_,contactSpeed,54.F);
            position_=boundedTravel(position_,speed);
        }
        if (!firstPose && !reachable(position_)) {
            const auto retreat=boundedTravel(target_,contactSpeed);
            if (previousEyeVisible && reachable(retreat)) {
                position_=retreat;
            } else if (clear(previousEye,previousTarget) && clear(target_,previousTarget)) {
                // The previous sight line provides a swept path around the corner.
                const auto previousSight=subtract(previousTarget,previousEye);
                float hidden=0, visible=1;
                for (unsigned attempt=0; attempt<12; ++attempt) {
                    const float fraction=(hidden+visible)*.5F;
                    const auto point=addVectors(previousEye,scaleVector(previousSight,fraction));
                    if (clear(target_,point)) visible=fraction;
                    else hidden=fraction;
                }
                const auto point=addVectors(previousEye,scaleVector(previousSight,std::min(1.F,visible+.0075F)));
                position_=reachable(point) ? point : previousTarget;
            } else {
                position_=previousEye;
            }
        }
        if (followActor) {
            const auto centerOffset=Vector{0.F,followActor->centerOffset,0.F};
            const auto oldCenter=addVectors(previousActorAnchor,centerOffset);
            const auto newCenter=addVectors(actorAnchor_,centerOffset);
            const auto oldEye=subtract(previousEye,oldCenter);
            const bool clearHistory=!firstPose &&
                clearsFollowCapsule(oldEye,oldEye,followActor->halfHeight,followActor->radius);
            const auto outsideActor = [&](const Vector& point) {
                const auto eyeRelativeToActor=subtract(point,newCenter);
                const auto from=clearHistory ? oldEye : eyeRelativeToActor;
                return clearsFollowCapsule(from,eyeRelativeToActor,followActor->halfHeight,followActor->radius);
            };
            const auto safe = [&](const Vector& point) { return reachable(point) && outsideActor(point); };
            if (!outsideActor(position_) || (firstPose && !reachable(position_))) {
                if (!firstPose && safe(previousEye)) {
                    // Keep the furthest valid point on the retreat from the last lens position.
                    const auto travel=subtract(position_,previousEye);
                    float low=0.F, high=1.F;
                    for (unsigned attempt=0; attempt<12; ++attempt) {
                        const float t=(low+high)*.5F;
                        const auto point=addVectors(previousEye,scaleVector(travel,t));
                        if (safe(point)) low=t;
                        else high=t;
                    }
                    position_=addVectors(previousEye,scaleVector(travel,low));
                } else {
                    // The desired ray can be blocked before it leaves the capsule.
                    float closest=0.F;
                    for (const float rotation : {-45.F,45.F,-90.F,90.F,180.F}) {
                        const auto ray=direction(settings,yaw_+rotation,pitch_);
                        const auto alternate=addVectors(target_,scaleVector(ray,clearBoom(target_,ray)/distance_));
                        const auto point=firstPose ? alternate : boundedTravel(alternate,contactSpeed);
                        const float gap=vectorLength(subtract(point,target_));
                        if (gap>closest && safe(point)) {
                            position_=point;
                            closest=gap;
                        }
                    }
                }
            }
        }
        actual_=distance_*vectorLength(subtract(position_,target_))/vectorLength(offset);
    }
    float yaw() const { return yaw_; } float pitch() const { return pitch_; }
    float distance() const { return distance_; } float actualDistance() const { return actual_; }
    const Vector& position() const { return position_; } const Vector& target() const { return target_; }
    float fovIncrease() const { return fovIncrease_*.017453292519943295F; }
    static float opacity(Vector eye, Vector anchor, const game::Character& actor,
                         const game::ThirdPersonCamera& settings) {
        if (settings.fadeFar<=0) return 1;
        auto point=internal::subtract(eye,anchor);
        point[1]-=actor.centerOffset;
        point[1]-=std::clamp(point[1],-actor.halfHeight,actor.halfHeight);
        const float clearance=internal::vectorLength(point)-actor.radius;
        const float t=std::clamp((clearance-settings.fadeNear)/(settings.fadeFar-settings.fadeNear),0.F,1.F);
        return t*t*(3-2*t);
    }
private:
    static bool clearsFollowCapsule(const Vector& from, const Vector& to, float halfHeight, float radius) {
        using namespace internal;
        const auto travel = subtract(to, from);
        const auto gapSquared = [&](float t) {
            auto point = addVectors(from, scaleVector(travel, std::clamp(t, 0.F, 1.F)));
            point[1] -= std::clamp(point[1], -halfHeight, halfHeight);
            return dot(point, point);
        };
        float closest = std::min(gapSquared(0.F), gapSquared(1.F));
        const float horizontalSquared = travel[0] * travel[0] + travel[2] * travel[2];
        if (horizontalSquared > 0.F) {
            const float projection = -(from[0] * travel[0] + from[2] * travel[2]);
            closest = std::min(closest, gapSquared(projection / horizontalSquared));
        }
        const float travelSquared = dot(travel, travel);
        if (travelSquared > 0.F) {
            const float projection = -dot(from, travel);
            const float cap = halfHeight * travel[1];
            closest = std::min({closest, gapSquared((projection + cap) / travelSquared),
                               gapSquared((projection - cap) / travelSquared)});
        }
        return closest >= radius * radius;
    }
    static void validate(const game::ThirdPersonCamera& s) {
        if(s.minimumDistance>s.maximumDistance||s.distance<s.minimumDistance||s.distance>s.maximumDistance
            ||s.minimumPitch>s.maximumPitch||s.collisionRadius<=0||s.response<=0
            ||s.fadeNear<0||s.fadeFar<0||(s.fadeNear>0&&s.fadeNear>=s.fadeFar))
            throw std::invalid_argument("Invalid third-person camera settings");
    }
    Vector direction(const game::ThirdPersonCamera& settings) const {
        return direction(settings,yaw_,pitch_);
    }
    Vector direction(const game::ThirdPersonCamera&,float yaw,float pitch) const {
        constexpr float radians=.017453292519943295F;const float y=yaw*radians,p=pitch*radians;
        return {-std::sin(y)*std::cos(p)*distance_+std::cos(y)*shoulder_,
                std::sin(p)*distance_,std::cos(y)*std::cos(p)*distance_+std::sin(y)*shoulder_};
    }
    void place(const game::ThirdPersonCamera& settings) {
        const auto offset=direction(settings);
        for(unsigned i=0;i<3;++i)position_[i]=target_[i]+offset[i]*(actual_/distance_);
    }
    Vector position_{},target_{},actorAnchor_{},previousTargetStep_{};
    std::array<float,2> sampledOrbit_{},previousOrbitStep_{};
    float yaw_=0,pitch_=15,distance_=4,actual_=4; bool ready_=false;
    float shoulder_=0,fovIncrease_=0;
    bool sweptPose_=false;
};
}
