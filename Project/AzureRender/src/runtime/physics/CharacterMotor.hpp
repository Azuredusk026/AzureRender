#pragma once

#include "ecs/GameComponents.hpp"
#include "runtime/physics/MovementSample.hpp"
#include <algorithm>
#include <cmath>

namespace azurerender::motor {
using Vector = std::array<float,3>;
struct History : MovementSample {
    float buffer=-1, grace=-1;
    bool spent=false;
};

inline Vector steer(Vector current, Vector goal, const game::Character& config,
                    bool supported, float dt) {
    const bool idle=goal[0]==0 && goal[2]==0;
    const float rate=idle ? config.braking*(supported?1.F:config.airBraking)
                          : config.acceleration*(supported?1.F:config.airControl);
    if (supported && current[0]*goal[0]+current[2]*goal[2]<0) {
        const float magnitude=std::hypot(current[0],current[2]);
        const float stop=magnitude/(config.acceleration*config.reversalRatio);
        const float fraction=std::max(0.F,1-dt/stop);
        current[0]*=fraction;
        current[2]*=fraction;
        if (dt<=stop) return current;
        dt-=stop;
    }
    const float dx=goal[0]-current[0], dz=goal[2]-current[2];
    const float distance=std::hypot(dx,dz);
    const float t=distance>0 ? std::min(1.F,rate*dt/distance) : 0;
    current[0]+=dx*t;
    current[2]+=dz*t;
    return current;
}

inline bool consumeJump(History& h,const game::Character& config,bool pressed,bool grounded,float dt) {
    if (grounded) {
        h.spent=false;
        h.grace=config.coyoteSeconds;
    } else h.grace-=dt;
    h.buffer=pressed ? config.jumpBufferSeconds : h.buffer-dt;
    const bool requested=pressed || (config.jumpBufferSeconds>0 && h.buffer>=-1.e-6F);
    if (!requested || h.spent || (!grounded && (h.grace< -1.e-6F || config.coyoteSeconds==0)))
        return false;
    h.buffer=-1;
    h.spent=true;
    h.grace=0;
    ++h.takeoffs;
    return true;
}

inline float turn(float yaw,const Vector& velocity,const game::Character& config,float dt) {
    if (std::hypot(velocity[0],velocity[2])<=.01F) return yaw;
    const float desired=std::atan2(velocity[0],velocity[2])*57.295779513F-config.forwardYaw;
    const float limit=config.turnSpeed*dt;
    return std::remainder(yaw+std::clamp(std::remainder(desired-yaw,360.F),-limit,limit),360.F);
}

inline Vector intent(const game::Character& config, Vector previous, float x, float z, bool velocity,
                     bool steering, bool walking, float& yaw, float dt) {
    const float speed = velocity ? 1.F : config.speed / std::max(1.F, std::hypot(x,z));
    const Vector requested{x*speed, 0, z*speed};
    if (!config.inertialMovement || !steering) return requested;
    previous[1] = 0;
    const auto desired = steer(previous, requested, config, walking, dt);
    yaw = turn(yaw, desired, config, dt);
    return desired;
}

inline void record(History& h,Vector actual,Vector support,Vector normal,bool grounded,
                   bool steep,bool launched,float verticalBeforeHit,float facing,float dt) {
    using Phase=game::MovementPhase;
    game::MovementBlackboard next;
    next.grounded=grounded&&!launched;
    next.groundNormal=normal;
    const bool landed=h.tick && next.grounded && !h.last.grounded;
    next.phase=launched ? Phase::JumpTakeoff : landed ? Phase::Landing : next.grounded ?
        Phase::Grounded : steep ? Phase::SlopeSlide : Phase::Airborne;
    if (landed) {
        ++h.landings;
        h.impactSpeed=std::max(0.F,support[1]-verticalBeforeHit);
    }
    for (unsigned i=0;i<3;++i) {
        next.velocity[i]=actual[i]-support[i];
        if (h.tick) next.acceleration[i]=(next.velocity[i]-h.last.velocity[i])/dt;
    }
    if (std::hypot(next.velocity[0],next.velocity[2])>.01F)
        next.directionDegrees=std::remainder(std::atan2(next.velocity[0],next.velocity[2])
                                             *57.295779513F-facing,360.F);
    h.last=next;
    h.support=support;
    ++h.tick;
}
}
