#pragma once
#include "runtime/physics/CharacterMotor.hpp"
#include "runtime/MovementAnimationBinding.hpp"

namespace {
constexpr float motorStep=1.F/60;

void checkMotorWindows() {
    game::Character c;
    c.airControl=.25F;
    c.airBraking=0;
    c.reversalRatio=2;
    motor::History h;
    check(!motor::consumeJump(h,c,true,false,motorStep),"Spawning in air grants no coyote jump");
    check(motor::consumeJump(h,c,false,true,motorStep),"Landing consumes an early edge");
    check(!motor::consumeJump(h,c,true,false,motorStep),"A second press cannot launch in air");
    h={};
    motor::consumeJump(h,c,false,true,motorStep);
    for(int i=0;i<5;++i) motor::consumeJump(h,c,false,false,motorStep);
    check(motor::consumeJump(h,c,true,false,motorStep),"Inclusive coyote boundary");
    h={};
    motor::consumeJump(h,c,false,true,motorStep);
    for(int i=0;i<6;++i) motor::consumeJump(h,c,false,false,motorStep);
    check(!motor::consumeJump(h,c,true,false,motorStep),"Expired coyote window");
    for(int i=0;i<6;++i) motor::consumeJump(h,c,false,false,motorStep);
    check(!motor::consumeJump(h,c,false,true,motorStep),"Expired jump buffer");
    c.jumpBufferSeconds=c.coyoteSeconds=0;
    check(motor::consumeJump(h,c,true,true,motorStep),"Immediate jump with both windows disabled");
    const motor::Vector start{1,0,0}, reverse{-4,0,0};
    const auto braking=motor::steer(start,reverse,c,true,motorStep);
    check(std::abs(braking[0]-.2F)<1e-5F,"Reversal spends time removing old momentum");
    check(std::abs(motor::steer(braking,reverse,c,true,motorStep)[0]+.3F)<1e-5F,
          "Only remaining reversal time accelerates");
    check(motor::steer(start,{},c,false,motorStep)==start,"Airborne release retains momentum");
    check(std::abs(motor::steer(start,reverse,c,false,motorStep)[0]-.9F)<1e-5F,"Bounded air control");
}

void checkMotorWorld() {
    RuntimeLifecycle r;
    setup(r);
    auto& w=r.world();
    const auto hero=r.entity("hero");
    auto& actor=*w.tryGet<game::Character>(hero);
    actor.inertialMovement=true;
    actor.airBraking=0;
    game::Animator animator;
    animator.state="authored";animator.playbackRate=.72F;animator.locomotion=true;
    w.addComponent(hero,animator);
    GameRuntime g(r,application::systems(),application::legacyConfiguration());
    check(!g.physics().movement(hero),"No sample before first fixed step");
    for(int i=0;i<30;++i)g.advance(1./60);
    const auto* board=w.tryGet<game::MovementBlackboard>(hero);
    check(board && board->grounded && board->phase==game::MovementPhase::Grounded,"Authoritative ground sample");
    const auto spawnLandings=g.physics().movement(hero)->landings;
    auto graph=AnimationStateMachine::parse(nlohmann::json::parse(R"({
        "schemaVersion":6,"initial":"rest",
        "parameters":[{"name":"grounded","type":"bool","default":true},
                      {"name":"phase","type":"int","default":0},
                      {"name":"forwardSpeed","type":"float","default":0}],
        "states":[{"name":"rest","clip":0},{"name":"lift","clip":1}],
        "transitions":[{"from":"rest","to":"lift","conditions":[
            {"parameter":"grounded","value":false},{"parameter":"phase","value":1},
            {"parameter":"forwardSpeed","op":">","value":3}]}]
    })"));
    const auto* played=w.tryGet<game::Animator>(hero);
    check(played->state=="authored" && played->playbackRate==.72F,"Graph owns animation and playback rate");
    g.input().key(87,true);
    for(int i=0;i<16;++i)g.advance(1./60);
    g.input().key(32,true);g.advance(1./60);
    check(board->phase==game::MovementPhase::JumpTakeoff && board->velocity[1]>0,"One takeoff edge");
    bindMovementParameters(graph,w,hero);
    graph.advance(motorStep);
    check(graph.state()=="lift","Published relative speed and phase drive animation conditions");
    g.input().key(87,false);
    g.advance(1./30);
    check(board->phase==game::MovementPhase::Airborne && board->velocity[2]<-3.5F,"Airborne inertia");
    int landing=0;
    for(int i=0;i<100;++i) {
        g.advance(1./60);
        if(board->phase==game::MovementPhase::Landing) ++landing;
    }
    const auto sample=g.physics().movement(hero);
    if (sample) std::cout<<"Movement ticks "<<sample->tick<<" spawn landings "<<spawnLandings
        <<" takeoffs "<<sample->takeoffs<<" landings "<<sample->landings<<" impact "<<sample->impactSpeed<<'\n';
    check(sample && sample->tick==g.steps() && sample->takeoffs==1 && sample->landings==spawnLandings+1 &&
          sample->impactSpeed>3 && landing==1,"Held jump produces one complete arc");
    actor.inertialMovement=false;
    g.advance(1./60);
    check(!w.has<game::MovementBlackboard>(hero) && !g.physics().movement(hero),"Controller switch clears stale state");
}

std::array<float,3> sampleRate(int hz) {
    RuntimeLifecycle r;
    setup(r);
    const auto hero=r.entity("hero");
    auto& actor=*r.world().tryGet<game::Character>(hero);
    actor.inertialMovement=true;
    actor.airBraking=.05F;
    game::ThirdPersonCamera camera;
    camera.target="hero";
    camera.sprintFov=7;
    camera.recoveryResponse=4;
    r.world().addComponent(hero,camera);
    GameRuntime g(r,application::systems(),application::legacyConfiguration());
    g.input().key(87,true);
    g.input().key(340,true);
    for(int i=0;i<hz;++i)g.advance(1./hz);
    const auto selection=g.renderCamera();
    check(g.hasCamera() && selection.view, "Sprint test must follow the moving hero");
    check(selection.view->fov>CameraViewDescriptor{}.fov+.1F,"Sprint reaches the render lens");
    g.input().key(32,true);
    for(int i=0;i<hz*2;++i)g.advance(1./hz);
    const auto sample=g.physics().movement(hero);
    check(sample && sample->tick==180 && sample->takeoffs==1 && sample->last.grounded,
          "Render rate cannot consume events or change the fixed clock");
    return r.world().tryGet<ecs::TransformComponent>(hero)->translation;
}

void checkMovingSupport() {
    RuntimeLifecycle r;
    setup(r);
    auto& world=r.world();
    const auto hero=r.entity("hero"), floor=r.entity("ground");
    world.tryGet<game::RigidBody>(floor)->kinematic=true;
    world.tryGet<game::Character>(hero)->inertialMovement=true;
    PhysicsWorld physics;
    for (int i=0;i<30;++i) physics.step(r,motorStep,{});
    for (int i=0;i<60;++i) {
        world.tryGet<ecs::TransformComponent>(floor)->translation[0]+=motorStep;
        physics.step(r,motorStep,{});
    }
    const auto result=physics.movement(hero);
    check(result && result->last.grounded && std::abs(result->last.velocity[0])<.02F &&
          std::abs(result->support[0]-1)<.02F &&
          std::abs(world.tryGet<ecs::TransformComponent>(hero)->translation[0]-1)<.04F,
          "Moving ground carries an idle actor once without feeding gait");
}

float pushTravel(float mass,float strength) {
    RuntimeLifecycle r;
    setup(r);
    auto& w=r.world();
    const auto hero=r.entity("hero"),box=w.createEntity();
    auto& actor=*w.tryGet<game::Character>(hero);
    actor.inertialMovement=true;actor.pushForce=strength;
    w.addComponent(box,ecs::TransformComponent{{1.6F,.41F,0},{},{1,1,1}});
    game::RigidBody body;
    body.halfExtent={.4F,.4F,.4F};body.dynamic=true;body.mass=mass;
    w.addComponent(box,body);
    PhysicsWorld physics;
    for(int i=0;i<80;++i)physics.step(r,motorStep,{{hero,{3,0,false,true,true}}});
    return w.tryGet<ecs::TransformComponent>(box)->translation[0]-1.6F;
}

void checkWalkableRest() {
    RuntimeLifecycle r;
    setup(r);
    auto& w=r.world();
    const auto hero=r.entity("hero");
    w.tryGet<game::Character>(hero)->inertialMovement=true;
    w.tryGet<ecs::TransformComponent>(hero)->translation={0,5,0};
    const auto ramp=w.createEntity();
    w.addComponent(ramp,ecs::TransformComponent{{0,3,0},{22,0,0},{1,1,1}});
    game::RigidBody body;
    body.halfExtent={3,.1F,5};
    w.addComponent(ramp,body);
    PhysicsWorld physics;
    const auto position=[&] { return w.tryGet<ecs::TransformComponent>(hero)->translation; };
    for (int i=0; i<90; ++i) physics.step(r,motorStep,{});
    const auto rest=position();
    check(rest[1]>2.5F && physics.grounded(hero),"Ramp contact required for a resting test");
    for (int i=0; i<180; ++i) {
        physics.step(r,motorStep,{});
        const auto p=position();
        check(physics.grounded(hero) && std::hypot(p[0]-rest[0],p[1]-rest[1],p[2]-rest[2])<.002F,
              "A braked character must hold a walkable incline");
    }
    for (int i=0; i<18; ++i) physics.step(r,motorStep,{{hero,{0,2,false,true,true}}});
    check(position()[2] > rest[2]+.15F,"Static friction must release on movement");
    physics.step(r,motorStep,{{hero,{0,0,true,true,true}}});
    check(physics.velocity(hero)[1]>0 && !physics.grounded(hero),"Jump must release slope support");
}

void checkSteepSupport() {
    RuntimeLifecycle r;
    setup(r);
    auto& w=r.world();
    const auto hero=r.entity("hero");
    w.tryGet<game::Character>(hero)->inertialMovement=true;
    w.tryGet<ecs::TransformComponent>(hero)->translation={0,5,0};
    const auto ramp=w.createEntity();
    w.addComponent(ramp,ecs::TransformComponent{{0,3,0},{55,0,0},{1,1,1}});
    game::RigidBody b;b.halfExtent={2,.1F,3};
    w.addComponent(ramp,b);
    PhysicsWorld physics;
    bool slid=false;
    for(int i=0;i<90;++i) {
        physics.step(r,motorStep,{});
        const auto& board=*w.tryGet<game::MovementBlackboard>(hero);
        if (board.phase==game::MovementPhase::SlopeSlide) {
            check(!board.grounded && board.groundNormal[1]<.71F,"Steep slope cannot provide walk support");
            slid |= board.velocity[1]<-.1F;
        }
    }
    check(slid,"Gravity slides a controller down steep ground");
}

void checkFollowLens() {
    ThirdPersonCamera lens;
    game::ThirdPersonCamera c;
    c.recoveryResponse=2;c.shoulderResponse=6;c.sprintFov=9;c.fovResponse=6;
    c.fadeNear=.2F;c.fadeFar=1.2F;
    const game::Character actor;
    lens.reset({},c);
    lens.update({},c,motorStep,[](auto,auto,float){return .25F;},nullptr,1);
    check(lens.actualDistance()<=1 && lens.fovIncrease()>0 && lens.fovIncrease()<.1571F,"Instant collision and damped FOV");
    const float shortArm=lens.actualDistance(),fov=lens.fovIncrease();
    lens.update({},c,motorStep,[](auto,auto,float){return 1.F;});
    check(lens.actualDistance()>shortArm && lens.actualDistance()<shortArm+.12F &&
          lens.fovIncrease()<fov,"Independent boom and lens recovery");
    check(ThirdPersonCamera::opacity({.4F,0,0},{},actor,c)==0 &&
          std::abs(ThirdPersonCamera::opacity({1,0,0},{},actor,c)-.5F)<1e-5F &&
          ThirdPersonCamera::opacity({2,0,0},{},actor,c)==1,"Fade follows capsule clearance");
    auto registry=reflection::makeRuntimeRegistry();
    auto doc=registry.encode("azure.third-person-camera",&c);
    doc["data"]["fadeNear"]=2;
    bool rejected=false;
    try{registry.decode("azure.third-person-camera",&c,doc);}catch(const std::invalid_argument&){rejected=true;}
    check(rejected && c.fadeNear==.2F,"Reject reversed fade interval atomically");
    // A tangential obstacle vanishes if the shoulder feeds back the compressed boom length.
    ThirdPersonCamera grazing;
    c.shoulder=.4F;
    grazing.reset({},c);
    grazing.orbit(-90.F/c.sensitivity,0,c);
    const auto edge=[](auto,auto ray,float){return ray[2]<-.32F?.6F:1.F;};
    for(int i=0;i<140;++i)grazing.update({},c,motorStep,edge);
    const auto stable=grazing.actualDistance();
    check(stable<2.5F,"Shoulder settles against the obstacle");
    for(int i=0;i<50;++i) {
        grazing.update({},c,motorStep,edge);
        check(std::abs(grazing.actualDistance()-stable)<.001F,"No camera pumping at a fixed grazing angle");
    }
}

void checkCapsulePivot() {
    // Both control profiles must expose the same physical trajectory, regardless
    // of whether the artist's pivot is at the feet or at the capsule center.
    const auto sample = [](bool inertial, float centerOffset) {
        RuntimeLifecycle runtime;
        setup(runtime);
        auto& world = runtime.world();
        const auto hero = runtime.entity("hero");
        auto& actor = *world.tryGet<game::Character>(hero);
        actor.inertialMovement = inertial;
        actor.centerOffset = centerOffset;
        actor.halfHeight = .7F;
        actor.radius = .25F;
        const float pivotHeight = actor.halfHeight + actor.radius - centerOffset;
        auto& position = world.tryGet<ecs::TransformComponent>(hero)->translation;
        position[1] = pivotHeight + .35F;
        PhysicsWorld physics;
        for (int i=0; i<60; ++i) physics.step(runtime,motorStep,{});
        check(physics.grounded(hero) && std::abs(position[1]-pivotHeight)<.005F,
              "The capsule base settles on the floor for either model pivot");
        std::array<float,90> trajectory{};
        for (std::size_t i=0; i<trajectory.size(); ++i) {
            physics.step(runtime,motorStep,{{hero,{0,0,i==0}}});
            trajectory[i] = position[1] - pivotHeight;
            check(trajectory[i]>-.005F,"The capsule must not sink below the floor at touchdown");
        }
        check(trajectory.front()>.07F && std::abs(trajectory.back())<.005F && physics.grounded(hero),
              "Takeoff keeps its vertical impulse and returns to the authored pivot");
        physics.step(runtime,motorStep,{{hero,{0,0,true}}});
        position[1]=pivotHeight+2;
        physics.step(runtime,motorStep,{});
        check(physics.velocity(hero)[1]<0 && !physics.grounded(hero),
              "Relocation clears the preceding jump velocity and support");
        return trajectory;
    };
    const auto first=sample(false,0), second=sample(true,.95F);
    for (std::size_t i=0; i<first.size(); ++i)
        check(std::abs(first[i]-second[i])<.001F,"Matching jump arcs for both input profiles");
}

void checkModernMovement() {
    checkCapsulePivot();
    checkMotorWindows();
    checkMotorWorld();
    checkMovingSupport();
    check(sampleRate(30)==sampleRate(60) && sampleRate(60)==sampleRate(120),
          "The same fixed movement must survive frame regrouping");
    checkWalkableRest();
    checkSteepSupport();
    const float light=pushTravel(12,160), heavy=pushTravel(180,160), disabled=pushTravel(12,0);
    std::cout<<"Push distances "<<light<<" "<<heavy<<" "<<disabled<<'\n';
    check(light>.4F && heavy<light*.7F && disabled<.05F,"Bounded contact impulse respects mass and strength");
    checkFollowLens();
}
}
