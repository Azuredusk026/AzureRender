#pragma once
#include "runtime/camera/FollowCollision.hpp"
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
        yaw_ = 0; pitch_ = std::clamp(initialPitch,settings.minimumPitch,settings.maximumPitch);
        sampledOrbit_ = {yaw_,pitch_};
        slopeOffset_=0;
        sweptPose_ = false;
        shoulder_=settings.shoulder;
        fovIncrease_=0;
        distance_ = actual_ = settings.distance; ready_ = true; place(direction(yaw_,pitch_));
    }
    void orbit(float x, float y, const game::ThirdPersonCamera& settings) {
        validate(settings);
        yaw_ = std::remainder(yaw_ + x*settings.sensitivity,360.0F);
        pitch_ = std::clamp(pitch_ + y*settings.sensitivity,settings.minimumPitch,settings.maximumPitch);
    }
    void zoom(float amount, const game::ThirdPersonCamera& settings) {
        validate(settings); distance_ = std::clamp(distance_-amount*.5F,settings.minimumDistance,settings.maximumDistance);
    }
    // Keep a downhill view clear without feeding the terrain correction back
    // into the player's orbit. A cross slope has no effect on the boom.
    void followSlope(const Vector& normal, float limit, float dt) {
        const float angle=yaw_*radians;
        const float rise=normal[0]*std::sin(angle)-normal[2]*std::cos(angle);
        const float grade=std::max(0.F,std::atan2(rise,std::max(.1F,normal[1]))/radians);
        const float goal=std::clamp(grade+5.F-pitch_,0.F,std::min(limit,grade));
        const float gain=1.F-std::exp(-(goal>slopeOffset_ ? 10.F : 3.5F)*dt);
        slopeOffset_+=std::clamp((goal-slopeOffset_)*gain,-60.F*dt,60.F*dt);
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
            const float yawDelta=std::remainder(yaw_-sampledOrbit_[0],360.F)*radians;
            shoulder_*=std::max(0.F,std::cos(yawDelta));
            shoulder_+=(settings.shoulder-shoulder_)*damp(settings.shoulderResponse);
        } else shoulder_=settings.shoulder;
        fovIncrease_ += (settings.sprintFov*std::clamp(sprintFraction,0.F,1.F)-fovIncrease_)
                        *damp(settings.fovResponse);
        const float response=damp(settings.response); target[1]+=settings.targetHeight;
        for(unsigned i=0;i<3;++i)target_[i]+=(target[i]-target_[i])*response;
        const float viewPitch=std::min(settings.maximumPitch,pitch_+slopeOffset_);
        const auto offset=direction(yaw_,viewPitch);
        // Spring-arm length is the safe portion of the requested sweep.
        const auto clearBoom = [&](const Vector& origin,const Vector& ray) {
            const float fraction=std::clamp(sweep(origin,ray,settings.collisionRadius),0.F,1.F);
            return fraction==1.F ? distance_ : std::max(.05F,distance_*fraction-.03F);
        };
        float allowed=clearBoom(target_,offset);
        const auto targetStep=subtract(target_,previousTarget);
        const float yawStep=std::remainder(yaw_-sampledOrbit_[0],360.F), pitchStep=viewPitch-sampledOrbit_[1];
        sampledOrbit_={yaw_,viewPitch};
        // Reserve travel for retracting before a corner. Translation and orbit share
        // a single swept arm; stop when even a zero-length future arm cannot constrain it.
        const float lensStep=vectorLength(targetStep)+std::hypot(yawStep,pitchStep)*radians*vectorLength(offset);
        const float budget=contactSpeed*dt;
        if (sweptPose_ && lensStep>1.e-5F && lensStep<=budget*.5F) {
            const float retract=budget*.7F;
            for (float step=1; step<=16 && step*retract<allowed; ++step) {
                const auto origin=addVectors(target_,scaleVector(targetStep,step));
                const auto pitch=std::clamp(viewPitch+pitchStep*step,settings.minimumPitch,settings.maximumPitch);
                allowed=std::min(allowed,clearBoom(origin,direction(yaw_+yawStep*step,pitch))+step*retract);
            }
        }
        actual_=allowed<actual_?allowed:actual_+(allowed-actual_)*damp(settings.recoveryResponse);
        place(offset);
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
                camera_collision::clearsFollowCapsule(oldEye,oldEye,followActor->halfHeight,followActor->radius);
            const auto outsideActor = [&](const Vector& point) {
                const auto eyeRelativeToActor=subtract(point,newCenter);
                const auto from=clearHistory ? oldEye : eyeRelativeToActor;
                return camera_collision::clearsFollowCapsule(from,eyeRelativeToActor,followActor->halfHeight,followActor->radius);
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
                    // Only search when neither the requested ray nor a retreat is safe.
                    const auto candidate = [&](float delta) {
                        const auto ray=direction(yaw_+delta,viewPitch);
                        const auto end=addVectors(target_,scaleVector(ray,clearBoom(target_,ray)/distance_));
                        return firstPose ? end : boundedTravel(end,contactSpeed);
                    };
                    if (const auto point=camera_collision::findClearOrbit(
                            followActor->radius,settings.collisionRadius,previousEye,candidate,safe))
                        position_=*point;
                }
            }
        }
        actual_=distance_*vectorLength(subtract(position_,target_))/vectorLength(offset);
    }
    float yaw() const { return yaw_; } float pitch() const { return pitch_; }
    float distance() const { return distance_; } float actualDistance() const { return actual_; }
    const Vector& position() const { return position_; } const Vector& target() const { return target_; }
    float fovIncrease() const { return fovIncrease_*radians; }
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
    static void validate(const game::ThirdPersonCamera& s) {
        if(s.minimumDistance>s.maximumDistance||s.distance<s.minimumDistance||s.distance>s.maximumDistance
            ||s.minimumPitch>s.maximumPitch||s.collisionRadius<=0||s.response<=0
            ||s.fadeNear<0||s.fadeFar<0||(s.fadeNear>0&&s.fadeNear>=s.fadeFar))
            throw std::invalid_argument("Invalid third-person camera settings");
    }
    static constexpr float radians=.017453292519943295F;
    static constexpr float contactSpeed=36.F;
    static constexpr float initialPitch=15.F;
    Vector direction(float yaw,float pitch) const {
        const float y=yaw*radians,p=pitch*radians;
        return {-std::sin(y)*std::cos(p)*distance_+std::cos(y)*shoulder_,
                std::sin(p)*distance_,std::cos(y)*std::cos(p)*distance_+std::sin(y)*shoulder_};
    }
    void place(const Vector& offset) {
        for(unsigned i=0;i<3;++i)position_[i]=target_[i]+offset[i]*(actual_/distance_);
    }
    Vector position_{},target_{},actorAnchor_{};
    std::array<float,2> sampledOrbit_{};
    float yaw_=0,pitch_=initialPitch,distance_=4,actual_=4; bool ready_=false;
    float shoulder_=0,fovIncrease_=0,slopeOffset_=0;
    bool sweptPose_=false;
};
}
