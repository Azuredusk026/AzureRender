#include "animation/LookAt.hpp"
#include "animation/FootPlantBend.hpp"
#include "animation/PosePostProcessStack.hpp"
#include "animation/PresentedPose.hpp"
#include "runtime/GameComponents.hpp"
#include "runtime/PhysicsWorld.hpp"
#include "OzzLegFixture.hpp"
#include <iostream>
#include <stdexcept>

namespace {
using namespace azurerender;
using Json = nlohmann::json;

void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

template<class Func> void rejects(Func run) {
    try { run(); } catch (const std::invalid_argument&) { return; }
    throw std::runtime_error("Expected a rejected binding");
}

std::shared_ptr<LoadedAsset> rig() {
    auto asset = std::make_shared<LoadedAsset>();
    asset->nodes = {
        {"base",-1,{0,.95F,0}}, {"left",0,{-.1F,0,0}}, {"kneeL",1,{0,-.45F,.01F}},
        {"ankleL",2,{0,-.45F,-.01F}}, {"right",0,{.1F,0,0}}, {"kneeR",4,{0,-.45F,.01F}},
        {"ankleR",5,{0,-.45F,-.01F}}, {"head",0,{0,.5F,0}}, {"strand",7,{0,0,.2F}},
        {"tip",8,{0,-.2F,0}}
    };
    asset->animations.resize(1);
    asset->animations[0].endTime = 1;
    return asset;
}

Json config() {
    return Json::parse(R"({
        "schemaVersion":6,
        "footPlant":{"schemaVersion":1,"alignSlope":true,
          "pelvis":{"path":"base","maximumDrop":0.08,"responseSeconds":0.05},
          "legs":[{"joints":["left","kneeL","ankleL"],"sole":[0,0,0]},
                  {"joints":["right","kneeR","ankleR"],"sole":[0,0,0]}],
          "contacts":[{"clip":0,"left":[0,1],"right":[0,1]}]},
        "lookAt":{"schemaVersion":1,"targetModel":[3,1.4,0],
            "bones":[{"path":"base/head","localForward":[0,0,1],"maxAngleDegrees":60,"weight":0.5}]},
        "springBones":{"schemaVersion":1,"resetDistance":0.5,
            "chains":[{"id":"tail","bones":["base/head/strand","base/head/strand/tip"]}],
            "colliders":[{"bone":"base","start":[0,0,0],"end":[0,0.4,0],"radius":0.07}]}
    })");
}

void combined(bool reuse = false) {
    SceneDocument scene;
    SceneNode ground, actor;
    ground.id = "surface";
    constexpr float inclination = 5.F * .01745329252F;
    ground.rotation = {5.F,0,0};
    ground.translation = {0,-1.F / std::cos(inclination),0};
    actor.id = "actor";
    actor.translation = {0,1,0};
    scene.nodes = {ground,actor};
    RuntimeLifecycle runtime;
    runtime.loadScene(scene);
    game::RigidBody floor;
    floor.halfExtent = {5,1,5};
    runtime.world().addComponent(runtime.entity("surface"),floor);
    const auto entity = runtime.entity("actor");
    runtime.world().addComponent(entity,game::Character{});
    runtime.start();
    PhysicsWorld physics;
    for (int i=0; i<90; ++i) physics.step(runtime,1.F/60,{});
    check(physics.grounded(entity),"Test character did not settle");

    const auto asset = rig();
    const auto prepared = std::make_shared<PreparedAssetAnimations>(*asset);
    auto model = scene::identityMatrix();
    auto graph = config();
    if (reuse) graph["reuseSampledPose"] = true;
    PosePostProcessStack stack(graph);
    stack.bind("synthetic",asset,prepared);
    const auto step = [&] {
        NodeAnimationFrame frame;
        frame.samples.push_back({0,.1,1,true,0});
        stack.evaluate(frame,model,runtime,physics,entity,1./60,true);
        check(frame.expression && frame.expression->runtimeBones,"Missing procedural pose");
        check(bool(frame.inertialPose) == reuse,"Wrong sample reuse policy");
        auto sampled = samplePresentedAnimationPose(*asset,frame);
        auto direct = frame;
        direct.inertialPose.reset();
        const auto reference = samplePresentedAnimationPose(*asset,direct,prepared.get());
        check(reference.nodeWorldMatrices == sampled.nodeWorldMatrices,"Procedural modifiers changed the shared base");
        const auto finalPose = applyExpressionPose(*asset,sampled,*frame.expression);
        check(reference.nodeWorldMatrices == samplePresentedAnimationPose(*asset,frame).nodeWorldMatrices,
              "Rendering wrote back into the shared sample");
        return finalPose;
    };
    auto pose = step();
    check(stack.springBoneObservation().at("reset"),"Initial spring frame must reset");
    const auto joint = stack.springBoneObservation().at("joints").at(0);
    check(joint.at("tail").at(0).get<float>() > .095F,"Spring anchor must follow the aimed head");
    check(joint.at("nearestCollider") == "base","Torso capsule must be consulted");
    check(std::abs(stack.lookAtObservation().at("bones")[0].at("angleDegrees").get<float>()-30.F)<.001F,
          "Aim must limit before weighting");
    const float initialDrop = stack.footPlantObservation().at("pelvisDrop");
    check(initialDrop>0 && initialDrop<.05F,"Pelvis must ease into a lower support");
    for (int i=0; i<45; ++i) pose = step();
    const float drop = stack.footPlantObservation().at("pelvisDrop");
    check(drop>.048F && drop<.051F,"Pelvis drop did not converge");
    check(std::abs(pose.local[0].translation[1]-(.95F-drop))<1e-5F,"Rendered pelvis lost translation");
    for (const auto& foot : stack.footPlantObservation().at("feet").get<Json::array_t>()) {
        check(foot.at("planted") && std::abs(foot.at("sole").at(1).get<float>())<.001F,
              "Foot lock lost while pelvis converged");
    }
    for (const auto ankle : {3,6}) {
        const auto normal = foot_plant::basis(pose.nodeWorldMatrices[ankle],1);
        check(std::abs(normal[2]-std::sin(inclination))<.001F,"Presented ankle must align to the physical slope");
    }
    check(!stack.springBoneObservation().at("reset") && stack.springBoneObservation().at("steps")==2,
          "Spring chain must use the fixed clock");
    model[12] = 1.F;
    step();
    check(stack.springBoneObservation().at("reset"),"Teleport must reset the spring chain");
    NodeAnimationFrame moving;
    moving.samples.push_back({0,.1,1,true,0});
    auto offset = std::make_shared<RuntimeBoneLayer>();
    offset->bones.push_back({7,"head",{0,0,0,1},Vector3{0,1.5F,0}});
    auto overlay = std::make_shared<ExpressionPose>();
    overlay->runtimeBones = offset;
    moving.expression = overlay;
    stack.evaluate(moving,model,runtime,physics,entity,1./60,true);
    check(stack.springBoneObservation().at("reset"),"Anchor teleport must reset even when the model is still");

    auto broken = config();
    broken["footPlant"]["pelvis"]["path"] = "base/left";
    rejects([&] { PosePostProcessStack invalid(broken); invalid.bind("synthetic",asset,prepared); });
}

void bendContinuity() {
    using foot_plant::BendRange;
    using foot_plant::swingDisplacement;
    const Vector3 stride{0,0,.1F}, walking{0,0,3}, speed{0,0,6};
    const auto advance=swingDisplacement(stride,{},walking,{},1./60,.1F,.5F);
    check(std::abs(advance[2]-.5F)<1e-5F,"Preview distance must be bounded");
    auto lower=walking;
    lower[1]=-.16F;
    check(swingDisplacement(stride,{},lower,{},1./60,.1F,1)==Vector3{},
          "A free descending leg must not anticipate the departing tread");
    check(swingDisplacement(stride,{},lower,{0,-.16F,0},1./60,.1F,.5F)==advance,
          "Descent must be relative to the carrier");
    auto descent=swingDisplacement({},stride,lower,{},1./60,.1F,1,true);
    check(std::abs(descent[2]+.2F)<1e-5F,"Loaded descent sweep covers at most two steps");
    check(swingDisplacement({},stride,walking,{},1./60,.1F,1)==Vector3{} &&
          swingDisplacement(stride,{},speed,speed,1./60,.1F,1)==Vector3{} &&
          swingDisplacement(stride,{},walking,{},0,.1F,1)==Vector3{} &&
          swingDisplacement(stride,{},walking,{},1./60,0,1)==Vector3{},
          "Retreat, stationary platform-relative feet and disabled lookahead have no lead");
    const Vector3 hip{0,1,0}, knee{0,.6F,.15F}, ankle{0,.2F,0};
    for (float hz : {30.F,60.F,120.F}) {
        const auto range=BendRange::make(hip,knee,ankle,{},0,1./hz);
        check(range && range->accepts(ankle) && !range->accepts({0,-.1F,0}),
              "A planted foot must remain within the current bend range");
        const auto released=range->release({0,-.1F,0});
        check(range->accepts(released) && std::abs(range->applied(released)+300.F/hz)<.01F,
              "A lost support must not pull the knee straight");
        const auto raised=range->release({0,.9F,0});
        foot_plant::BendHistory history{};
        foot_plant::BendLimits swingLimits{};
        history.correction=18.F;
        check(!history.releaseSwing(swingLimits,1./hz),"Disabled preview must preserve free flight");
        swingLimits.swingPreviewSeconds=.1F;
        check(history.releaseSwing(swingLimits,1./hz) && !history.releaseSwing(swingLimits,0) &&
              !history.releaseSwing(swingLimits,.1),"Swing release needs a continuous step");
        check(std::abs(history.releasedAngle(swingLimits,1./hz)-(18.F-120.F/hz))<1e-4F,
              "Swing clearance release must respect the preview horizon");
        history.correction=-.1F;
        check(!history.releaseSwing(swingLimits,1./hz),"A free leg must not gain a negative offset");
        auto freeFoot=ankle;
        freeFoot[1]+=range->swingLift(ankle,{0,1,0},18.F+300.F/hz);
        check(std::abs(range->applied(freeFoot)-18.F-300.F/hz)<.01F,
              "Free swing must be able to anticipate a rise above the stance correction limit");
        auto preview=ankle;
        preview[1]+=range->previewLift(ankle,{0,1,0});
        check(std::abs(range->applied(preview)-300.F/hz)<.01F,"Support preview must respect the correction rate");
        check(range->accepts(raised) && std::abs(range->applied(raised)-300.F/hz)<.01F,
              "A raised target must not fold the knee in one frame");
    }
    check(!BendRange::make(hip,knee,knee,{},0,.1),"Degenerate shin cannot acquire a lock");
    const auto edge=BendRange::make(hip,knee,ankle,{},24,1./60);
    check(edge && !edge->accepts(ankle),"Retain swing lift when a stair ends");
    auto lowered=ankle;
    lowered[1]+=edge->remainingLift(ankle,{0,1,0});
    check(std::abs(edge->applied(lowered)-19.F)<.01F,"High steps must unwind at the configured rate");
    check(!BendRange::make(hip,{0,.5F,0},{0,0,0},{},0,.01),
          "Acquisition must wait when the source knee cannot bend safely in one step");
    auto cfg=config();
    cfg["footPlant"]["bendLimits"]=Json::object();
    PosePostProcessStack valid(cfg);
    for (const auto& invalid : {Json(false),Json{{"minimumDegrees",-1}},Json{{"swingPreviewSeconds",-.01}},
             Json{{"swingPreviewSeconds",.21}},
             Json{{"maximumCorrectionDegrees",91}},Json{{"correctionDegreesPerSecond",0}}}) {
        cfg["footPlant"]["bendLimits"]=invalid;
        rejects([&]{PosePostProcessStack stack(cfg);});
    }
}

void aimOnly() {
    auto cfg = config().at("lookAt");
    cfg.erase("targetModel");
    cfg["targetNode"] = "marker";
    auto asset = rig();
    PosePostProcessStack stack(Json{{"lookAt",cfg}});
    stack.bind("synthetic",asset,std::make_shared<PreparedAssetAnimations>(*asset));
    RuntimeLifecycle runtime;
    PhysicsWorld physics;
    NodeAnimationFrame frame;
    auto model = scene::identityMatrix();
    model[12] = 5;
    stack.evaluate(frame,model,runtime,physics,0,0,true);
    check(!frame.expression && stack.lookAtObservation().at("missingTarget") == "marker",
          "Missing marker must preserve the authored pose");
    stack.evaluate(frame,model,runtime,physics,0,0,true,Vector3{4,1,0});
    check(frame.expression && stack.lookAtObservation().at("targetModel")[0]==-1,
          "World aim must transform to model coordinates");
    check(frame.expression->runtimeBones->bones.front().rotation[1]<0,"Aim must follow marker side");
    cfg["bones"][0]["weight"] = 2;
    rejects([&] { LookAt invalid(cfg); });

    const auto solution = foot_plant::solveTwoBoneKnee({0,1,0},{0,.5F,0},{0,0,0},{0,-2,0});
    check(solution && solution->ankle[1]>0 && solution->ankle[1]<.0001F,"Overreach must preserve lengths");
    check(!foot_plant::solveTwoBoneKnee({},{},{},{}),"Degenerate chain must skip evaluation");
}
}

int main() {
    try {
        combined();
        combined(true);
        rejects([] { PosePostProcessStack invalid(Json{{"reuseSampledPose",1}}); });
        rejects([] { PosePostProcessStack invalid(Json{{"reuseSampledPose","true"}}); });
        bendContinuity();
        aimOnly();
        std::cout << "Pose post-processing passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
