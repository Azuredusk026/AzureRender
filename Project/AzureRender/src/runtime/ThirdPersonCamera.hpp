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
        validate(settings); target_ = target; target_[1] += settings.targetHeight;
        yaw_ = 0; pitch_ = std::clamp(15.0F,settings.minimumPitch,settings.maximumPitch);
        sampledOrbit_ = {yaw_,pitch_};
        previousOrbitStep_ = {};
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
    void update(Vector target, const game::ThirdPersonCamera& settings, float dt, const Sweep& sweep) {
        using namespace internal;
        validate(settings); if (!std::isfinite(dt)||dt<0) throw std::invalid_argument("Invalid camera delta");
        if (!ready_) reset(target,settings);
        const auto previousEye=position_;
        const float previousDistance=actual_;
        const float response=1-std::exp(-settings.response*dt); target[1]+=settings.targetHeight;
        for(unsigned i=0;i<3;++i)target_[i]+=(target[i]-target_[i])*response;
        const auto offset=direction(settings);
        const auto clearBoom = [&](const Vector& ray) {
            const float fraction=std::clamp(sweep(target_,ray,settings.collisionRadius),0.0F,1.0F);
            return std::max(.05F,distance_*fraction-.03F);
        };
        constexpr float contactSpeed=36.F;
        const std::array<float,2> orbitStep{
            std::remainder(yaw_-sampledOrbit_[0],360.F), pitch_-sampledOrbit_[1]};
        const float angularStep=std::hypot(orbitStep[0],orbitStep[1]);
        const float stepChange=std::hypot(orbitStep[0]-previousOrbitStep_[0],
                                         orbitStep[1]-previousOrbitStep_[1]);
        sampledOrbit_={yaw_,pitch_};
        previousOrbitStep_=orbitStep;
        float allowed=clearBoom(offset);
        // Reserve part of the contact travel for contracting the boom during a steady turn.
        constexpr float radiansPerDegree=.017453292519943295F;
        const float contactTravel=contactSpeed*dt;
        if (angularStep>.001F && stepChange<=angularStep*.25F &&
            angularStep*radiansPerDegree*vectorLength(offset)<=contactTravel*.5F) {
            for (unsigned step=1; step<=6; ++step) {
                const float futurePitch=std::clamp(pitch_+orbitStep[1]*step,
                                                   settings.minimumPitch,settings.maximumPitch);
                const auto ray=direction(settings,yaw_+orbitStep[0]*step,futurePitch);
                allowed=std::min(allowed,clearBoom(ray)+contactTravel*.7F*step);
            }
        }
        actual_=allowed<actual_?allowed:actual_+(allowed-actual_)*response;
        place(settings);
        const auto clear = [&](const Vector& from,const Vector& to) {
            const auto travel=subtract(to,from);
            return dot(travel,travel)<1e-8F || sweep(from,travel,settings.collisionRadius)>=.9999F;
        };
        // Once the tracked sight line is occluded, the radial cast must provide immediate clearance.
        if (!clear(target_,previousEye)) return;
        const auto boundedTravel = [&](const Vector& goal,float speed) {
            const auto travel=subtract(goal,previousEye);
            const float length=vectorLength(travel);
            const float maximum=speed*dt;
            return length<=maximum ? goal : addVectors(previousEye,scaleVector(travel,maximum/length));
        };
        const bool occluded=allowed<distance_-.1F;
        if (previousDistance<distance_-.1F || occluded) {
            const float speed=occluded ? contactSpeed : std::clamp(.85F*settings.response*distance_,contactSpeed,54.F);
            position_=boundedTravel(position_,speed);
        }
        if (!clear(previousEye,position_) || !clear(target_,position_)) {
            const auto retreat=boundedTravel(target_,contactSpeed);
            position_=clear(previousEye,retreat) ? retreat : previousEye;
        }
        actual_=distance_*vectorLength(subtract(position_,target_))/vectorLength(offset);
    }
    float yaw() const { return yaw_; } float pitch() const { return pitch_; }
    float distance() const { return distance_; } float actualDistance() const { return actual_; }
    const Vector& position() const { return position_; } const Vector& target() const { return target_; }
private:
    static void validate(const game::ThirdPersonCamera& s) {
        if(s.minimumDistance>s.maximumDistance||s.distance<s.minimumDistance||s.distance>s.maximumDistance
            ||s.minimumPitch>s.maximumPitch||s.collisionRadius<=0||s.response<=0)throw std::invalid_argument("Invalid third-person camera settings");
    }
    Vector direction(const game::ThirdPersonCamera& settings) const {
        return direction(settings,yaw_,pitch_);
    }
    Vector direction(const game::ThirdPersonCamera& settings,float yaw,float pitch) const {
        constexpr float radians=.017453292519943295F;const float y=yaw*radians,p=pitch*radians;
        return {-std::sin(y)*std::cos(p)*distance_+std::cos(y)*settings.shoulder,
                std::sin(p)*distance_,std::cos(y)*std::cos(p)*distance_+std::sin(y)*settings.shoulder};
    }
    void place(const game::ThirdPersonCamera& settings) {
        const auto offset=direction(settings);
        for(unsigned i=0;i<3;++i)position_[i]=target_[i]+offset[i]*(actual_/distance_);
    }
    Vector position_{},target_{};
    std::array<float,2> sampledOrbit_{},previousOrbitStep_{};
    float yaw_=0,pitch_=15,distance_=4,actual_=4; bool ready_=false;
};
}
