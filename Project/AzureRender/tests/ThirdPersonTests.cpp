#include "app/ProjectRuntimeAssembly.hpp"
#include "runtime/ThirdPersonCamera.hpp"
#include "runtime/GameRuntime.hpp"
#include "runtime/GameInputReplay.hpp"
#include "runtime/PresentationRuntime.hpp"
#include "runtime/RuntimeSceneSnapshotCache.hpp"
#include "runtime/physics/PhysicsShapeFactory.hpp"
#include <charconv>
#include <filesystem>
#include <fstream>
#include <string_view>
#include "reflection/Registry.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
using namespace azurerender;
void check(bool value, const char* reason) { if (!value) throw std::runtime_error(reason); }
void setup(RuntimeLifecycle& runtime) {
    SceneDocument scene;
    SceneNode ground; ground.id="ground"; ground.translation={0,-1,0}; scene.nodes.push_back(ground);
    SceneNode hero; hero.id="hero"; hero.translation={0,1,0}; scene.nodes.push_back(hero);
    runtime.loadScene(scene);
    game::RigidBody floor; floor.halfExtent={30,1,30}; runtime.world().addComponent(runtime.entity("ground"),floor);
    runtime.world().addComponent(runtime.entity("hero"),game::Character{}); runtime.start();
}

void checkSlopeFollow() {
    ThirdPersonCamera camera;
    game::ThirdPersonCamera settings;
    camera.reset({},settings);
    const auto y0=camera.position()[1];
    const float manual=camera.pitch();
    const auto sample=[&](ThirdPersonCamera::Vector normal) {
        camera.followSlope(normal,12.F,1.F/60.F);
        camera.update({},settings,1.F/60.F,[](auto,auto,float){ return 1.F; });
        return camera.position()[1];
    };
    check(sample({.6F,.8F,0})==y0,"A cross slope must not tilt a downhill camera");
    const float first=sample({0,.8F,-.6F});
    for (int i=0;i<90;++i) sample({0,.8F,-.6F});
    const auto high=camera.position()[1];
    const float limit=settings.targetHeight+settings.distance*std::sin((manual+12.F)*.01745329252F);
    check(first>y0 && first<high && std::abs(high-limit)<.001F && camera.pitch()==manual,
          "Downhill assist must ease into the limit without changing manual pitch");
    for (int i=0;i<210;++i) sample({0,.8F,.6F});
    check(std::abs(camera.position()[1]-y0)<.001F,"Uphill travel must restore manual orbit");
    sample({0,.8F,-.6F});
    camera.reset({},settings);
    check(sample({0,1,0})==y0,"A scene reset clears the last slope");
}

void checkCameraSweepsAcrossFixedSteps() {
    RuntimeLifecycle runtime;
    SceneDocument scene;
    SceneNode wall;
    wall.id = "wall";
    wall.translation = {-1.8F, 1.48F, 1.6F};
    scene.nodes.push_back(wall);
    runtime.loadScene(scene);
    game::RigidBody body;
    body.halfExtent = {.94F, 1.48F, .07F};
    runtime.world().addComponent(runtime.entity("wall"), body);
    runtime.start();
    PhysicsWorld physics;
    constexpr float dt = 1.F / 60.F;
    physics.step(runtime, dt, {});

    using Vector = ThirdPersonCamera::Vector;
    const auto hit = [&](const Vector& from, const Vector& travel, float radius) {
        return physics.sphereSweep(from, travel, radius);
    };
    const auto sweep = [&](const Vector& from, const Vector& travel, float radius) {
        const auto result = hit(from, travel, radius);
        return result ? result->fraction : 1.F;
    };
    const auto between = [&](const Vector& from, const Vector& to) {
        return hit(from, {to[0] - from[0], to[1] - from[1], to[2] - from[2]}, .2F);
    };
    game::ThirdPersonCamera settings;
    settings.distance = 2.22F;
    settings.shoulder = 0;
    settings.targetHeight = 0;
    constexpr Vector target{0, 1.29F, 0};
    ThirdPersonCamera camera;
    camera.reset(target, settings);
    camera.orbit(17.F / settings.sensitivity, 9.7F / settings.sensitivity, settings);
    camera.update(target, settings, dt, sweep);
    const auto first = camera.position();
    camera.zoom(-3.56F, settings);
    camera.orbit(20.F / settings.sensitivity, -.4F / settings.sensitivity, settings);
    camera.update(target, settings, dt, sweep);
    const auto middle = camera.position();
    camera.update(target, settings, dt, sweep);
    const auto last = camera.position();

    check(!between(first, middle) && !between(middle, last),
          "Each adjacent fixed-step camera sweep must clear the corner");
    check(!between(target, middle) && !between(target, last),
          "Both fixed-step camera poses must keep the target in sight");
    const auto skippedStep = between(first, last);
    check(skippedStep && skippedStep->entity == runtime.entity("wall"),
          "A chord that skips the intermediate fixed step crosses the corner");
}

void checkCameraAnticipatesSteadyOrbitAtCorner() {
    using Vector = ThirdPersonCamera::Vector;
    constexpr Vector pivot{};
    // Sweep a conservative radius-expanded box with an exposed outside corner.
    const auto sweep = [](const Vector& from, const Vector& delta, float radius) {
        const Vector lower{-3.66F-radius,-2.86F-radius,.26F-radius};
        const Vector upper{-1.14F+radius, 2.86F+radius,.31F+radius};
        float enter=0, exit=1;
        for (std::size_t axis=0; axis<3; ++axis) {
            if (std::abs(delta[axis]) < 1e-6F) {
                if (from[axis] < lower[axis] || from[axis] > upper[axis]) return 1.F;
                continue;
            }
            const float lowerHit=(lower[axis]-from[axis])/delta[axis];
            const float upperHit=(upper[axis]-from[axis])/delta[axis];
            enter=std::max(enter,std::min(lowerHit,upperHit));
            exit=std::min(exit,std::max(lowerHit,upperHit));
            if (enter>exit) return 1.F;
        }
        return enter;
    };
    const auto azimuth = [](const Vector& eye) {
        return std::atan2(-eye[0],eye[2]) * 57.2957795F;
    };
    game::ThirdPersonCamera settings;
    settings.targetHeight=0;
    settings.shoulder=.2F;
    settings.collisionRadius=.14F;
    ThirdPersonCamera camera;
    camera.reset(pivot,settings);
    auto previous=camera.position();
    float shortestBoom=settings.distance;
    for (unsigned frame=0; frame<120; ++frame) {
        camera.orbit(3.F/settings.sensitivity,0,settings);
        camera.update(pivot,settings,1.F/60.F,sweep);
        const auto eye=camera.position();
        const float step=std::remainder(azimuth(eye)-azimuth(previous),360.F);
        check(step>2.9F && step<3.1F,
              "A steady turn at a corner must not stall or catch up");
        const Vector travel{eye[0]-previous[0],eye[1]-previous[1],eye[2]-previous[2]};
        check(std::hypot(travel[0],travel[1],travel[2])<=.601F,
              "A steady turn must respect the contact camera travel budget");
        check(sweep(previous,travel,settings.collisionRadius)>=.9999F &&
                  sweep(pivot,eye,settings.collisionRadius)>=.9999F,
              "Prediction must preserve both sphere sweeps");
        shortestBoom=std::min(shortestBoom,camera.actualDistance());
        previous=eye;
    }
    check(shortestBoom<1.2F && camera.actualDistance()>3.9F,
          "The boom must compress for the corner and recover by the end of the turn");
}

void checkCameraAnticipatesSteadyTravelAtCorner() {
    using namespace azurerender::internal;
    using Vector = ThirdPersonCamera::Vector;
    const auto sweep = [](const Vector& from, const Vector& delta, float radius) {
        const Vector lower{-.5F-radius,-5.F-radius,1.45F-radius};
        const Vector upper{.5F+radius,5.F+radius,1.55F+radius};
        float enter=0, exit=1;
        for (std::size_t axis=0; axis<3; ++axis) {
            if (std::abs(delta[axis])<1e-6F) {
                if (from[axis]<lower[axis] || from[axis]>upper[axis]) return 1.F;
                continue;
            }
            const float lowerHit=(lower[axis]-from[axis])/delta[axis];
            const float upperHit=(upper[axis]-from[axis])/delta[axis];
            enter=std::max(enter,std::min(lowerHit,upperHit));
            exit=std::min(exit,std::max(lowerHit,upperHit));
            if (enter>exit) return 1.F;
        }
        return enter;
    };
    game::ThirdPersonCamera settings;
    settings.targetHeight=0;
    settings.shoulder=.2F;
    settings.collisionRadius=.14F;
    ThirdPersonCamera camera;
    camera.reset({-1.F,0,0},settings);
    auto previous=camera.position();
    float shortestBoom=settings.distance;
    for (unsigned frame=1; frame<=130; ++frame) {
        camera.update({-1.F+.02F*frame,0,0},settings,1.F/60.F,sweep);
        const auto eye=camera.position();
        const auto travel=subtract(eye,previous);
        check(sweep(previous,travel,settings.collisionRadius)>=.9999F &&
                  sweep(camera.target(),subtract(eye,camera.target()),settings.collisionRadius)>=.9999F,
              "Walking into a wall corner must keep both camera sweeps clear");
        check(vectorLength(travel)<=.601F,"Steady travel at a corner must keep the contact travel budget");
        shortestBoom=std::min(shortestBoom,camera.actualDistance());
        previous=eye;
    }
    check(shortestBoom<1.2F && camera.actualDistance()>3.9F,
          "The camera contracts at the wall and recovers after walking past it");
}

void checkOrbitBoundary() {
    using Vector = ThirdPersonCamera::Vector;
    using camera_collision::findClearOrbit;
    const auto project = [](float delta) { return Vector{delta,0,0}; };
    for (float boundary : {12.3F, 36.7F, 71.2F, 112.6F}) {
        const auto best = findClearOrbit(.3F, .14F, {}, project, [&](Vector point) {
            return point[0] >= boundary || point[0] < -boundary - 1.F;
        });
        check(best && (*best)[0] >= boundary && (*best)[0] - boundary < .16F,
              "Follow lens must refine the visible boundary, not jump to a fixed orbit");
    }
    const auto tied = findClearOrbit(.3F,.14F,{10,0,0},project,
        [](Vector point){ return std::abs(point[0]) >= 28.F; });
    check(tied && (*tied)[0] > 0, "Symmetric clearance should preserve the nearer lens path");
    unsigned calls = 0;
    const auto blocked = findClearOrbit(2.F,.01F,{},project,[&](Vector){ ++calls; return false; });
    check(!blocked && calls <= 48, "Fully blocked orbit must terminate within a bounded sweep budget");
}

void checkObstructedBoomOutsideFollowCapsule() {
    using namespace azurerender::internal;
    using Vector = ThirdPersonCamera::Vector;
    RuntimeLifecycle runtime;
    SceneDocument scene;
    SceneNode wall;
    wall.id = "wall";
    wall.translation = {0.F, 1.25F, .36F};
    scene.nodes.push_back(wall);
    runtime.loadScene(scene);
    game::RigidBody body;
    body.halfExtent = {.75F, 2.F, .01F};
    runtime.world().addComponent(runtime.entity("wall"), body);
    runtime.start();
    PhysicsWorld physics;
    constexpr float dt = 1.F / 60.F;
    physics.step(runtime, dt, {});
    game::ThirdPersonCamera settings;
    settings.targetHeight = 1.F;
    settings.shoulder = 0.F;
    settings.collisionRadius = .14F;
    game::Character actor;
    actor.centerOffset = .9F;
    const auto cast = [&](const Vector& origin, const Vector& displacement, float radius) {
        const auto hit = physics.sphereSweep(origin, displacement, radius);
        return hit ? hit->fraction : 1.F;
    };
    const auto lensGap = [&](const Vector& eye, const Vector& anchor) {
        const float center = anchor[1] + actor.centerOffset;
        const float axisY = std::clamp(eye[1], center - actor.halfHeight, center + actor.halfHeight);
        return std::hypot(eye[0] - anchor[0], eye[1] - axisY, eye[2] - anchor[2]);
    };
    const auto verifyMovement = [&](const std::array<Vector, 6>& anchors, bool requireLegacyFailure) {
        ThirdPersonCamera ordinary;
        ThirdPersonCamera following;
        ordinary.reset(anchors.front(), settings);
        following.reset(anchors.front(), settings);
        ordinary.orbit(90.F / settings.sensitivity, 0.F, settings);
        following.orbit(90.F / settings.sensitivity, 0.F, settings);
        ordinary.update(anchors.front(), settings, dt, cast);
        following.update(anchors.front(), settings, dt, cast, &actor);
        ordinary.orbit(-90.F / settings.sensitivity, 0.F, settings);
        following.orbit(-90.F / settings.sensitivity, 0.F, settings);
        auto oldAnchor = anchors.front();
        float legacyGap = settings.distance;
        for (std::size_t i = 0; i < 20; ++i) {
            const auto& anchor = anchors[std::min(i, anchors.size() - 1)];
            const auto before = following.position();
            ordinary.update(anchor, settings, dt, cast);
            following.update(anchor, settings, dt, cast, &actor);
            const auto eye = following.position();
            legacyGap = std::min(legacyGap, lensGap(ordinary.position(), anchor));
            for (unsigned sample = 1; sample <= 4; ++sample) {
                const float t = static_cast<float>(sample) / 4.F;
                const auto lens = addVectors(before, scaleVector(subtract(eye, before), t));
                const auto current = addVectors(oldAnchor, scaleVector(subtract(anchor, oldAnchor), t));
                check(lensGap(lens, current) >= actor.radius - 1e-4F,
                      "A blocked boom must keep the lens outside its moving follow capsule");
            }
            check(cast(before, subtract(eye, before), settings.collisionRadius) >= .9999F &&
                  cast(following.target(), subtract(eye, following.target()), settings.collisionRadius) >= .9999F,
                  "Follow capsule protection must retain both environment sweeps");
            oldAnchor = anchor;
        }
        if (requireLegacyFailure) {
            check(legacyGap < actor.radius - .02F, "The wall fixture must exercise unbounded retreat");
        }
    };
    verifyMovement({}, true);
    // Local displacements from the six consecutive actor samples around the atrium obstruction.
    const std::array<Vector, 6> atriumMotion{{
        {}, {-.0420837F,-.0023696F,-.0187330F}, {-.0834789F,-.0043063F,-.0383625F},
        {-.1245832F,-.0055771F,-.0585365F}, {-.1682954F,-.0025778F,-.0734167F},
        {-.2115388F,-.0000439F,-.0894041F}
    }};
    verifyMovement(atriumMotion, false);
}

nlohmann::json observeFollowContacts(PresentationRuntime& presentation, GameRuntime& game,
    RuntimeLifecycle& runtime, SceneDocument& scene, RuntimeSceneSnapshotCache& sceneCache,
    ecs::Entity actor, const std::string& actorId, const azurerender::game::Character& character,
    const ecs::TransformComponent& transform, float radius, double elapsed,
    const std::optional<ThirdPersonCamera::Vector>& lastEye) {
    using Json = nlohmann::json;
    using namespace internal;
    const auto capsuleBase = transform.translation[1] + character.centerOffset -
        character.halfHeight - character.radius;
    const float normalY = std::cos(character.maximumSlope * .01745329252F);
    const auto floorAt = [&](const ThirdPersonCamera::Vector& point) -> Json {
        const float reach = character.stepHeight + character.radius;
        const auto floor = game.physics().staticFloorHeight(
            {point[0],capsuleBase-reach,point[2]}, capsuleBase+character.radius, normalY);
        return floor ? Json(*floor) : Json(nullptr);
    };
    presentation.update(elapsed);
    game.renderScene(scene,sceneCache);
    presentation.updateCharacterPose(scene.renderDescription(),game.physics(),elapsed,true);
    const auto feet = presentation.footPlantObservation(actorId);
    Json markers = Json::array();
    if (feet.contains("feet")) {
        for (const auto& foot : feet.at("feet")) {
            markers.push_back({{"planted",foot.at("planted")},{"confidence",foot.at("confidence")},
                {"weight",foot.at("weight")},{"sole",foot.at("sole")},{"anchor",foot.at("anchor")},
                {"floorY",floorAt(foot.at("sole").get<ThirdPersonCamera::Vector>())}});
        }
    }
    Json blend = Json::array();
    for (const auto& animation : presentation.animations()) {
        if (animation.node != actorId) continue;
        for (const auto& sample : animation.samples)
            blend.push_back({{"clip",sample.clip},{"time",sample.time},{"weight",sample.weight}});
    }
    Json supportBody = nullptr;
    if (game.physics().grounded(actor)) {
        const auto hit = game.physics().sphereSweep(
            {transform.translation[0],capsuleBase+character.radius,transform.translation[2]},
            {0.F,-2.F*character.radius,0.F},.005F,actor);
        if (hit) {
            const auto* body = runtime.world().tryGet<azurerender::game::RigidBody>(hit->entity);
            if (body && !body->trigger && !body->dynamic && !body->kinematic)
                supportBody=runtime.nodeId(hit->entity);
        }
    }
    const auto lens = game.renderCameraPosition();
    const auto sight = game.renderCameraTarget();
    const auto sweep = [&](const ThirdPersonCamera::Vector& from) -> Json {
        const auto displacement = subtract(lens,from);
        if (dot(displacement,displacement)<1e-8F) return nullptr;
        const auto hit=game.physics().sphereSweep(from,displacement,radius,actor,SweepTriangleFaces::Both);
        if (!hit || hit->fraction>=.9999F) return nullptr;
        return {{"fraction",hit->fraction},{"node",runtime.nodeId(hit->entity)}};
    };
    const float center = transform.translation[1]+character.centerOffset;
    const float axisY = std::clamp(lens[1],center-character.halfHeight,center+character.halfHeight);
    const float axisGap = std::hypot(lens[0]-transform.translation[0],lens[1]-axisY,lens[2]-transform.translation[2]);
    return {{"capsuleBaseY",capsuleBase},{"floorY",floorAt(transform.translation)},
        {"actualVelocity",game.physics().actualVelocity(actor)},{"supportBody",std::move(supportBody)},
        {"feet",std::move(markers)},{"footPlant",feet},
        {"blend",std::move(blend)},{"sightHit",sweep(sight)},
        {"pathHit",lastEye ? sweep(*lastEye) : Json(nullptr)},
        {"lensToCapsuleAxisM",axisGap},{"boomM",vectorLength(subtract(lens,sight))},
        {"cameraRadiusM",radius},{"characterRadiusM",character.radius},
        {"cameraObstructed",game.camera().actualDistance()<game.camera().distance()-.1F}};
}


void observeProjectReplay(
    const std::filesystem::path& projectFile, const std::filesystem::path& actionFile,
    const std::string& actorId, unsigned frameCount, const std::filesystem::path& reportFile, bool observeContacts) {
    using Json = nlohmann::json;
    check(frameCount > 0, "Expected a positive frame count");
    const auto project = Project::load(projectFile);
    RuntimeLifecycle runtime;
    runtime.start();
    LevelSession levels(project, runtime);
    GameRuntime game(runtime, application::systems(), application::configuration(project));
    game.physics().setMeshResolver(collisionMeshAssets(levels.assets()));
    game.physics().validateScene(runtime);
    auto scripts = application::scripts(project, runtime, game, levels.assets());
    scripts->setLevelSession(levels);
    game.setBeforeStep([&](double dt) { scripts->fixedStep(dt); });
    game.setEventHandler([&](const PhysicsEvent& event) { scripts->dispatch(event); });
    game.setInteractionHandler([&](const InteractionTarget& target) { scripts->dispatchInteraction(target); });

    std::ifstream source(actionFile);
    check(source.good(), "Cannot open input replay");
    Json actions;
    source >> actions;
    auto replay = GameInputReplay::parse(actions);
    Json samples = Json::array();
    std::unique_ptr<PresentationRuntime> presentation;
    SceneDocument sceneScratch;
    RuntimeSceneSnapshotCache sceneCache;
    std::optional<ThirdPersonCamera::Vector> lastEye;
    float cameraRadius=0;
    if (observeContacts) {
        presentation=std::make_unique<PresentationRuntime>(runtime,levels,false);
        scripts->setAudioTransport(*presentation);
        std::string cameraNode;
        runtime.world().each<azurerender::game::ThirdPersonCamera>([&](auto entity,const auto& camera) {
            const auto node=runtime.nodeId(entity);
            if (camera.target==actorId && (cameraNode.empty() || node<cameraNode)) {
                cameraNode=node;
                cameraRadius=camera.collisionRadius;
            }
        });
        check(cameraRadius>0, "Contacts require an authored follow camera for the actor");
    }
    constexpr float step = 1.F / 60.F;
    for (unsigned index = 0; index < frameCount; ++index) {
        const unsigned frame=index+1;
        if (levels.loading()) levels.poll();
        replay.apply(frame, game, &levels);
        const auto elapsed=game.advance(frame == 1 ? 0.F : step);
        const auto actor = runtime.entity(actorId);
        const auto* transform = runtime.world().tryGet<ecs::TransformComponent>(actor);
        const auto* character = runtime.world().tryGet<azurerender::game::Character>(actor);
        check(transform && character, "Observed actor needs a transform and an authored character capsule");
        Json observation={{"frame",frame},{"position",transform->translation},
            {"grounded",game.physics().grounded(actor)},
            {"hasFollowCamera",game.hasCamera()},{"interpolatedFollowLens",game.renderCameraPosition()},
            {"followTarget",game.renderCameraTarget()},{"fixedLens",game.camera().position()}};
        if (presentation) {
            observation["contacts"]=observeFollowContacts(*presentation,game,runtime,sceneScratch,sceneCache,
                actor,actorId,*character,*transform,cameraRadius,elapsed,lastEye);
            lastEye=game.renderCameraPosition();
            if (frame%300==0) std::cout << "Observed contact frames: " << frame << std::endl;
        }
        samples.push_back(std::move(observation));
    }
    check(scripts->errors().empty(), "Project script errors occurred during replay");
    check(!presentation || presentation->errors().empty(),
          !presentation || presentation->errors().empty() ? "" : presentation->errors().front().c_str());
    const auto view = game.renderCamera();
    scripts->shutdown();
    std::ofstream destination(reportFile);
    destination << Json{{"fixedSteps",game.steps()},{"replayedActions",replay.consumed()},
        {"actor",actorId},{"scene",levels.currentReference()},{"selectedViewNode",view.node},
        {"samples",std::move(samples)}}.dump();
    destination.flush();
    check(destination.good(), "Cannot write replay observation");
}


void checkVisibleFollowStartup() {
    using Vector = ThirdPersonCamera::Vector;
    constexpr double step = 1.0/60.0;
    game::ThirdPersonCamera camera;
    camera.target = "hero";
    camera.distance = 5.5F;
    camera.shoulder = .2F;
    const auto sceneAt = [](float x, bool blocked) {
        SceneDocument scene;
        SceneNode hero; hero.id="hero"; hero.translation={x,0,0}; scene.nodes.push_back(hero);
        SceneNode follow; follow.id="camera"; scene.nodes.push_back(follow);
        SceneNode floor; floor.id="ground"; floor.translation={x,-.25F,0}; scene.nodes.push_back(floor);
        if (blocked) {
            SceneNode pier; pier.id="pier"; pier.translation={x,.9F,.68F}; scene.nodes.push_back(pier);
        }
        return scene;
    };
    const auto configure = [&](RuntimeLifecycle& runtime) {
        game::Character actor; actor.centerOffset=.9F;
        runtime.world().addComponent(runtime.entity("hero"),actor);
        runtime.world().addComponent(runtime.entity("camera"),camera);
        game::RigidBody floor; floor.halfExtent={6,.25F,8};
        runtime.world().addComponent(runtime.entity("ground"),floor);
        if (const auto pier=runtime.entity("pier"); pier!=ecs::kInvalidEntity) {
            game::RigidBody body; body.halfExtent={.17F,.9F,.19F};
            runtime.world().addComponent(pier,body);
        }
    };
    bool allSightLinesClear=true;
    for (const bool blockedAtStart : {true,false}) {
        RuntimeLifecycle runtime;
        const auto first=sceneAt(0,blockedAtStart);
        const auto replacement=sceneAt(12,!blockedAtStart);
        runtime.loadScene(first);configure(runtime);runtime.start();
        GameRuntime game(runtime,application::systems(),application::legacyConfiguration());
        const auto observe = [&](const SceneDocument& scene, float x, bool blocked) {
            RuntimeLifecycle oracle;
            oracle.loadScene(scene);configure(oracle);oracle.start();
            PhysicsWorld physics;
            physics.step(oracle,static_cast<float>(step),{});
            const auto visible = [&](const Vector& from, const Vector& to) {
                const auto ray=internal::subtract(to,from);
                const auto hit=physics.sphereSweep(from,ray,camera.collisionRadius,oracle.entity("hero"),SweepTriangleFaces::Both);
                return !hit || hit->fraction>=.9999F;
            };
            ThirdPersonCamera desired;
            desired.reset({x,0,0},camera);
            check(visible(desired.target(),desired.position())!=blocked,
                  "The independent physics query must classify the fixture's requested boom");
            const auto steps=game.steps();
            const auto actor=runtime.entity("hero");
            const auto position=runtime.world().tryGet<ecs::TransformComponent>(actor)->translation;
            check(game.advance(0)==0 && game.steps()==steps &&
                  runtime.world().tryGet<ecs::TransformComponent>(actor)->translation==position,
                  "Publishing the starting view must not execute a physics step");
            const auto firstView=game.renderCamera();
            check(game.hasCamera() && firstView.view && firstView.node=="follow-camera" &&
                  std::abs(firstView.view->target[0]-x)<1e-5F, "The starting view must follow the current scene");
            check(game.advance(step)==step && game.steps()==steps+1,
                  "The first normal fixed step must execute exactly once");
            const auto secondView=game.renderCamera();
            check(secondView.view.has_value(),"The follow camera remains active on the first fixed step");
            const bool firstClear=visible(firstView.view->target,firstView.view->position);
            const bool secondClear=visible(secondView.view->target,secondView.view->position);
            std::cout << "Follow startup blocked=" << blocked << " currentSceneX=" << x
                      << " first=" << firstClear << " second=" << secondClear << '\n';
            allSightLinesClear &= firstClear && secondClear;
            if (!blocked)
                check(std::abs(internal::vectorLength(internal::subtract(firstView.view->position,firstView.view->target)) -
                               internal::vectorLength(internal::subtract(desired.position(),desired.target())))<.031F,
                      "The unobstructed entrance preserves the boom within the sweep margin");
        };
        observe(first,0,blockedAtStart);
        runtime.replaceScene(replacement,configure);
        observe(replacement,12,!blockedAtStart);
    }
    check(allSightLinesClear,"The original pillar must stay outside both visible startup sight lines");
}

#include "ModernMovementChecks.hpp"

int main(int argc, char** argv) { try {
    if (argc > 1) {
        const std::string_view mode(argv[1]);
        const bool observeContacts=mode=="--observe-project-contacts";
        check(argc == 7 && (mode=="--observe-project-replay" || observeContacts),
              "Usage: AzureThirdPersonTests --observe-project-replay|--observe-project-contacts project input actor frames report");
        const std::string_view count(argv[5]);
        unsigned frameCount = 0;
        const auto parsed = std::from_chars(count.data(), count.data() + count.size(), frameCount);
        check(parsed.ec == std::errc{} && parsed.ptr == count.data() + count.size(), "Invalid frame count");
        observeProjectReplay(std::filesystem::u8path(argv[2]), std::filesystem::u8path(argv[3]),
                             argv[4], frameCount, std::filesystem::u8path(argv[6]), observeContacts);
        return 0;
    }
    checkModernMovement();
    checkSlopeFollow();
    checkVisibleFollowStartup();
    checkOrbitBoundary();
    checkObstructedBoomOutsideFollowCapsule();
    checkCameraSweepsAcrossFixedSteps();
    checkCameraAnticipatesSteadyOrbitAtCorner();
    checkCameraAnticipatesSteadyTravelAtCorner();
    ThirdPersonCamera camera; game::ThirdPersonCamera settings;
    camera.orbit(90, 200, settings);
    check(camera.pitch()<=settings.maximumPitch && camera.pitch()>=settings.minimumPitch,"Camera pitch must clamp");
    camera.zoom(100,settings); check(camera.distance()>=settings.minimumDistance,"Zoom must clamp");
    camera.reset({0,1,0},settings); camera.update({0,1,0},settings,1.0F/60,[](auto,auto,float){return .3F;});
    const auto compressed=camera.actualDistance();
    check(compressed < settings.distance*.4F,"Sphere obstruction must shrink camera");
    camera.update({0,1,0},settings,1.0F/60,[](auto,auto,float){return 1.0F;});
    check(camera.actualDistance()>compressed && camera.actualDistance()<settings.distance,"Released camera must recover smoothly");
    ThirdPersonCamera turnAtWall;
    settings.distance=5.5F;
    settings.shoulder=.2F;
    const auto wallSweep=[](auto origin,auto travel,float radius) {
        const auto boundary=-5.05F+radius;
        if (travel[2]<0 && origin[2]>=boundary && origin[2]+travel[2]<boundary)
            return (boundary-origin[2])/travel[2];
        return 1.F;
    };
    turnAtWall.reset({0,0,-4.73F},settings);
    turnAtWall.update({0,0,-4.73F},settings,1.F/60.F,wallSweep);
    const auto beforeTurn=turnAtWall.position();
    turnAtWall.orbit(180.F/settings.sensitivity,0,settings);
    turnAtWall.update({0,0,-4.73F},settings,1.F/60.F,wallSweep);
    const auto afterTurn=turnAtWall.position();
    check(std::hypot(afterTurn[0]-beforeTurn[0],afterTurn[1]-beforeTurn[1],
                     afterTurn[2]-beforeTurn[2])<=.601F,
          "An abrupt occluded orbit must not jump across the full boom");
    for (int i=0;i<20;++i) turnAtWall.update({0,0,-4.73F},settings,1.F/60.F,wallSweep);
    check(turnAtWall.actualDistance()<.2F && turnAtWall.position()[2]>-4.85F,
          "The bounded orbit must still settle against the wall clearance");
    turnAtWall.orbit(-180.F/settings.sensitivity,0,settings);
    for (int i=0;i<22;++i) turnAtWall.update({0,0,-4.73F},settings,1.F/60.F,wallSweep);
    check(turnAtWall.actualDistance()>=5.4F,"The original long boom must recover before its obstruction flag deadline");
    RuntimeLifecycle first,second,third;setup(first);setup(second);setup(third);
    GameRuntime a(first,application::systems(),application::legacyConfiguration()),b(second,application::systems(),application::legacyConfiguration()),c(third,application::systems(),application::legacyConfiguration());
    for(auto* game:{&a,&b,&c}){game->setCameraYaw(90);game->input().key(87,true);}
    for(int i=0;i<60;++i)a.advance(1.0/30);
    for(int i=0;i<120;++i)b.advance(1.0/60);
    for(int i=0;i<240;++i)c.advance(1.0/120);
    auto position=[](RuntimeLifecycle& r){return r.world().tryGet<ecs::TransformComponent>(r.entity("hero"))->translation;};
    const auto pa=position(first),pb=position(second),pc=position(third);
    check(pa[0]>6 && std::abs(pa[2])<.01F,"Movement must follow camera yaw");
    for(unsigned axis=0;axis<3;++axis)check(std::abs(pa[axis]-pb[axis])<1e-5F&&std::abs(pa[axis]-pc[axis])<1e-5F,"30/60/120 Hz simulation must agree");
    c.advance(1.0/120);const auto rendered=c.renderScene();
    const auto hero=std::find_if(rendered.nodes.begin(),rendered.nodes.end(),[](const auto& n){return n.id=="hero";});
    check(hero!=rendered.nodes.end()&&hero->translation[0]<position(third)[0],"Render pose must interpolate between fixed steps");
    RuntimeLifecycle angles;setup(angles);GameRuntime angleGame(angles,application::systems(),application::legacyConfiguration());angleGame.advance(1.0/60);
    angles.world().tryGet<ecs::TransformComponent>(angles.entity("hero"))->rotation[1]=359;
    angleGame.advance(1.0/120);
    check(std::abs(angleGame.renderScene().nodes.at(1).rotation[1]+.5F)<1e-5F,"Render rotation must interpolate across angle wrap by the shortest arc");
    third.pause();const auto paused=c.renderScene();
    check(paused.nodes.at(1).translation==position(third),"Pause must show the current simulation pose");
    const auto steps=c.steps();c.advance(.1);check(c.steps()==steps,"Pause freezes simulation");
    third.step();c.advance(.1);check(c.steps()==steps+1,"Single step advances exactly once");
    b.input().setFocused(false);for(int i=0;i<60;++i)b.advance(1.0/60);
    check(!b.input().down("move-forward"),"Focus loss must clear input");
    const auto old=position(second);b.advance(1.0/60);check(std::abs(position(second)[0]-old[0])<.001F,"Braking must stop movement");
    auto hit=b.physics().sphereSweep({0,2,0},{0,-4,0},.25F,second.entity("hero"));
    check(hit&&hit->entity==second.entity("ground")&&hit->fraction<.5F,"Sphere sweep must hit the floor and ignore character");
    const auto panel=second.world().createEntity();
    second.world().addComponent(panel,ecs::TransformComponent{{0,0,4},{},{1,1,1}});
    game::RigidBody panelBody;panelBody.shape="mesh";panelBody.mesh="test-panel";
    second.world().addComponent(panel,panelBody);
    b.physics().setMeshResolver([](const std::string&){
        return CollisionMesh{CollisionTriangle{{{-2,0,0},{2,0,0},{0,4,0}}}};
    });
    b.advance(1.0/60);
    const auto frontHit=b.physics().sphereSweep({0,2,6},{0,0,-4},.25F,second.entity("hero"),SweepTriangleFaces::Both);
    const auto backHit=b.physics().sphereSweep({0,2,2},{0,0,4},.25F,second.entity("hero"),SweepTriangleFaces::Both);
    const auto defaultBackHit=b.physics().sphereSweep({0,2,2},{0,0,4},.25F,second.entity("hero"));
    check(!defaultBackHit,"Default sphere sweeps must remain front-face only");
    check(frontHit&&frontHit->entity==panel&&std::abs(frontHit->fraction-.4375F)<.001F,
        "Camera sweep must meet the front face of a collision triangle");
    check(backHit&&backHit->entity==panel&&std::abs(backHit->fraction-.4375F)<.001F,
        "Camera sweep must meet the back face of a collision triangle");

    auto registry=reflection::makeRuntimeRegistry();game::Character migrated;
    registry.decode("azure.character",&migrated,nlohmann::json::parse(R"({"type":"azure.character","version":1,"data":{"speed":3}})"));
    check(migrated.speed==3&&migrated.acceleration>0,"Version one components must gain controller defaults");
    game::ThirdPersonCamera invalidCamera;
    auto cameraEnvelope=registry.encode("azure.third-person-camera",&invalidCamera);
    cameraEnvelope["data"]["minimumDistance"]=6;
    bool rejected=false;
    try { registry.decode("azure.third-person-camera",&invalidCamera,cameraEnvelope); }
    catch(const std::invalid_argument&) { rejected=true; }
    check(rejected&&invalidCamera.minimumDistance==1,"Camera component must reject incompatible ranges atomically");
    RuntimeLifecycle cameraRuntime;setup(cameraRuntime);
    game::ThirdPersonCamera followHero;
    followHero.target = "hero";
    cameraRuntime.world().addComponent(cameraRuntime.entity("ground"),followHero);
    GameRuntime following(cameraRuntime,application::systems(),application::legacyConfiguration());following.advance(1.0/60);
    check(following.hasCamera(),"Configured camera must resolve its target");
    following.cameraInput(200,50,2);
    cameraRuntime.world().destroyEntity(cameraRuntime.entity("hero"));following.advance(1.0/60);
    check(!following.hasCamera(),"Deleted camera target must invalidate following");
    SceneDocument replacement;SceneNode newHero;newHero.id="hero";newHero.translation={10,1,0};replacement.nodes.push_back(newHero);
    cameraRuntime.replaceScene(replacement,[&](auto& runtime){runtime.world().addComponent(runtime.entity("hero"),followHero);});
    following.advance(1.0/60);
    check(following.hasCamera()&&following.camera().yaw()==0&&following.renderCameraTarget()[0]==10,
          "Scene replacement must resolve the new target and reset camera interpolation");
    RuntimeLifecycle route;setup(route);GameRuntime controller(route,application::systems(),application::legacyConfiguration());
    for(int i=0;i<60;++i)controller.advance(1.0/60);
    auto addBox=[&](const char* id,std::array<float,3> p,std::array<float,3> extent,std::array<float,3> angles=std::array<float,3>{}){
        const auto entity=route.world().createEntity();route.world().addComponent(entity,ecs::TransformComponent{p,angles,{1,1,1}});
        game::RigidBody body;body.halfExtent=extent;route.world().addComponent(entity,body);(void)id;return entity;
    };
    addBox("step",{1.2F,.1F,0},{.4F,.1F,1});
    addBox("wall",{4,1,0},{.1F,1,2});
    addBox("corner",{3,1,1.1F},{1,1,.1F});
    controller.input().key(68,true);float peak=0;
    for(int i=0;i<80;++i){controller.advance(1.0/60);peak=std::max(peak,position(route)[1]);}
    check(peak>1.05F,"Configured stairs must climb a twenty-centimeter step");
    check(position(route)[0]<3.65F,"Character capsule must stop at a wall");
    controller.input().key(83,true);for(int i=0;i<80;++i)controller.advance(1.0/60);
    check(position(route)[2]<.75F,"Diagonal movement must preserve wall-corner collision");
    RuntimeLifecycle slope;setup(slope);GameRuntime slopeGame(slope,application::systems(),application::legacyConfiguration());
    slope.world().tryGet<ecs::TransformComponent>(slope.entity("hero"))->translation={0,1,2};
    auto ramp=slope.world().createEntity();slope.world().addComponent(ramp,ecs::TransformComponent{{0,.5F,0},{20,0,0},{1,1,1}});
    game::RigidBody rampBody;rampBody.halfExtent={1,.1F,1.5F};slope.world().addComponent(ramp,rampBody);
    for(int i=0;i<60;++i)slopeGame.advance(1.0/60);slopeGame.input().key(87,true);float slopePeak=0;
    for(int i=0;i<75;++i){slopeGame.advance(1.0/60);slopePeak=std::max(slopePeak,position(slope)[1]);}
    check(slopePeak>1.6F&&position(slope)[2]<-1,"Walkable slope must preserve grounded climbing");
    RuntimeLifecycle steep;setup(steep);
    steep.world().tryGet<ecs::TransformComponent>(steep.entity("hero"))->translation={0,1,2};
    steep.world().tryGet<game::Character>(steep.entity("hero"))->maximumSlope=15;
    auto steepRamp=steep.world().createEntity();steep.world().addComponent(steepRamp,ecs::TransformComponent{{0,.5F,0},{20,0,0},{1,1,1}});
    steep.world().addComponent(steepRamp,rampBody);GameRuntime steepGame(steep,application::systems(),application::legacyConfiguration());
    for(int i=0;i<60;++i)steepGame.advance(1.0/60);steepGame.input().key(87,true);
    for(int i=0;i<75;++i)steepGame.advance(1.0/60);
    check(position(steep)[2]>0,"Slope limit must block climbing the same ramp when configured below its angle");
    RuntimeLifecycle buffered;setup(buffered);buffered.world().tryGet<ecs::TransformComponent>(buffered.entity("hero"))->translation[1]=.935F;
    GameRuntime bufferGame(buffered,application::systems(),application::legacyConfiguration());bufferGame.input().key(32,true);float jumpPeak=0;
    for(int i=0;i<35;++i){bufferGame.advance(1.0/60);jumpPeak=std::max(jumpPeak,position(buffered)[1]);}
    check(jumpPeak>1.8F,"Jump buffered before landing must fire once on contact");
    for(int i=0;i<100;++i)bufferGame.advance(1.0/60);
    check(bufferGame.physics().grounded(buffered.entity("hero")),"Held jump must not retrigger after landing");
    RuntimeLifecycle ledge;setup(ledge);GameRuntime ledgeGame(ledge,application::systems(),application::legacyConfiguration());for(int i=0;i<60;++i)ledgeGame.advance(1.0/60);
    ledge.world().destroyEntity(ledge.entity("ground"));for(int i=0;i<3;++i)ledgeGame.advance(1.0/60);
    ledgeGame.input().key(32,true);ledgeGame.advance(1.0/60);
    check(ledgeGame.physics().velocity(ledge.entity("hero"))[1]>4,"Coyote jump must work within one hundred milliseconds");
    RuntimeLifecycle expired;setup(expired);GameRuntime expiredGame(expired,application::systems(),application::legacyConfiguration());for(int i=0;i<60;++i)expiredGame.advance(1.0/60);
    expired.world().destroyEntity(expired.entity("ground"));for(int i=0;i<12;++i)expiredGame.advance(1.0/60);
    expiredGame.input().key(32,true);expiredGame.advance(1.0/60);
    check(expiredGame.physics().velocity(expired.entity("hero"))[1]<0,"Coyote jump must expire outside its window");
    auto replay=GameInputReplay::parse(nlohmann::json::parse(R"({"schemaVersion":1,"actions":[{"frame":0,"action":"key","key":87,"down":true},{"frame":2,"action":"focus","focused":false},{"frame":3,"action":"focus","focused":true}]})"));
    replay.apply(0,a);check(a.input().down("move-forward"),"Replay must use the normal input actions");
    replay.apply(3,a);check(!a.input().down("move-forward")&&replay.consumed()==3,"Replay focus loss must release held keys");
    auto loadingReplay=GameInputReplay::parse(nlohmann::json::parse(R"({"schemaVersion":1,"actions":[{"frame":0,"action":"preload-level","reference":"assets:/next.azurelevel"},{"frame":1,"action":"cancel-level"}]})"));
    bool missingSession=false;try{loadingReplay.apply(0,a);}catch(const std::exception&){missingSession=true;}
    check(missingSession,"Level replay must reject a missing level session");
    std::cout<<"Third-person camera, obstruction, camera-relative motion, fixed-step, focus, sweep and migration passed\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;} }
