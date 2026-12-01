#include "animation/AnimationCurve.hpp"
#include "animation/ExpressionPose.hpp"
#include "animation/PresentedPose.hpp"
#include "runtime/GameRuntime.hpp"
#include "runtime/LevelSession.hpp"
#include "runtime/PresentationRuntime.hpp"

#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using namespace azurerender;
using Json = nlohmann::json;

constexpr unsigned kBody = 0;
constexpr unsigned kMesh = 1;
constexpr unsigned kHead = 2;
constexpr float kEpsilon = 1e-5F;
constexpr double kStep = 1.0 / 60;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

LoadedAsset character(const std::filesystem::path& model) {
    auto asset = loadGltfAsset(model.u8string());
    require(asset.nodes.size() == 3 && asset.nodes[kBody].name == "TestRoot" &&
        asset.nodes[kMesh].name == "TexturedCube" && asset.nodes[kHead].name == "AnimatedJoint",
        "Expected the public gameplay test character");
    AssetAnimation idle;
    idle.name = "test-idle";
    idle.endTime = 1;
    AssetAnimation gesture = idle;
    gesture.name = "test-speaking-gesture";
    gesture.samplers.push_back({{0, 1}, {{0.3F, 0.1F, 0, 0}, {0.7F, 0.1F, 0, 0}}});
    gesture.channels.push_back({0, kBody, AssetAnimationPath::Translation});
    asset.animations = {idle, gesture};

    MorphTargetRange face;
    face.node = kMesh;
    face.firstVertex = 0;
    face.vertexCount = static_cast<std::uint32_t>(asset.vertices.size());
    face.targets.resize(2);
    face.targets[0].name = "TestLid";
    face.targets[1].name = "TestMouth";
    face.targets[0].positions.assign(face.vertexCount, {0, -0.02F, 0});
    face.targets[1].positions.assign(face.vertexCount, {0, 0, 0.03F});
    asset.morphRanges = {std::move(face)};
    asset.defaultMorphWeights.resize(asset.nodes.size());
    asset.defaultMorphWeights[kMesh] = {0, 0};
    return asset;
}

ExpressionPose expression(const LoadedAsset& asset, float blink, float mouth, float nodRadians) {
    ExpressionPose pose;
    pose.id = "speech-interruption-fixture";
    pose.skeletonFingerprint = expressionSkeletonFingerprint(asset);
    if (nodRadians != 0) {
        pose.bones.push_back({"TestRoot/AnimatedJoint", {},
            {std::sin(nodRadians / 2), 0, 0, std::cos(nodRadians / 2)}});
    }
    pose.morphs = {{"TestRoot/TexturedCube", "TestLid", blink},
        {"TestRoot/TexturedCube", "TestMouth", mouth}};
    return pose;
}

struct Observation {
    NodeAnimationFrame frame;
    AssetPose pose;
};

Observation observe(const PresentationRuntime& presentation, const LoadedAsset& model) {
    require(presentation.errors().empty() && presentation.animations().size() == 1,
        "The gameplay character must produce one presentation frame");
    const auto& frame = presentation.animations().at(0);
    require(frame.expression != nullptr, "The presentation frame must carry the face layers");
    const auto body = samplePresentedAnimationPose(model, frame);
    return {frame, applyExpressionPose(model, body, *frame.expression, frame.expressionWeight)};
}

Json receipt(const Observation& value, const PresentationRuntime& presentation) {
    const auto& head = value.pose.nodeWorldMatrices[kHead];
    return {{"clip", value.frame.clip}, {"previousClip", value.frame.previousClip},
        {"time", value.frame.time}, {"blend", value.frame.blend},
        {"bodyTranslation", value.pose.local[kBody].translation},
        {"headRotation", value.pose.local[kHead].rotation},
        {"headWorldPosition", {head[12], head[13], head[14]}},
        {"blink", value.pose.morphWeights[kMesh][0]}, {"mouth", value.pose.morphWeights[kMesh][1]},
        {"audioSources", presentation.soundCount()}, {"mixedEnergy", presentation.mixedEnergy()}};
}

Json verifyPauseResume(RuntimeLifecycle& runtime, PresentationRuntime& presentation, const LoadedAsset& model,
                       ecs::Entity actor) {
    GameRuntime game(runtime);
    auto& animator = *runtime.world().tryGet<game::Animator>(actor);
    auto& audio = *runtime.world().tryGet<game::AudioSource>(actor);
    audio.enabled = true;
    animator.state = "run";
    double elapsed = 0;
    game.setBeforeStep([&](double step) {
        elapsed += step;
        const auto phase = static_cast<float>(elapsed / (2 * kStep));
        animator.expression = expressionPoseToJson(
            expression(model, .05F + .6F * phase, .92F - .4F * phase, .16F * phase)).dump();
    });
    const auto starts = presentation.audioStarts();
    presentation.play(actor);
    presentation.update(game.advance(kStep));
    const auto before = receipt(observe(presentation, model), presentation);
    const auto energy = presentation.mixedEnergy();

    runtime.pause();
    for (int frame = 0; frame < 4; ++frame) {
        const auto gameDelta = game.advance(.05);
        require(gameDelta == 0, "Paused wall time may not advance the gameplay clock");
        presentation.update(gameDelta);
        require(receipt(observe(presentation, model), presentation) == before,
            "Pause must freeze the clip, body pose, head, blink, mouth and mixer output");
    }
    const auto paused = receipt(observe(presentation, model), presentation);

    runtime.resume();
    presentation.update(game.advance(kStep));
    const auto resumed = observe(presentation, model);
    require(std::abs(elapsed - 2*kStep) < kEpsilon && resumed.frame.clip == 1 &&
        std::abs(resumed.frame.time - 2*kStep) < kEpsilon,
        "Resume must advance exactly one gameplay step on the same clip");
    require(std::abs(resumed.pose.morphWeights[kMesh][0] - .65F) < kEpsilon &&
        std::abs(resumed.pose.morphWeights[kMesh][1] - .52F) < kEpsilon,
        "Blink and mouth must resume on the next authored sample");
    require(resumed.pose.local[kBody].translation[0] > before.at("bodyTranslation").at(0).get<float>() &&
        resumed.pose.local[kHead].rotation[0] > before.at("headRotation").at(0).get<float>(),
        "Body and head must move continuously after resume");
    require(presentation.audioStarts() == starts+1 && presentation.mixedEnergy() > energy,
        "Existing audio must continue after resume without a second play command");
    return {{"speaking", before}, {"paused", paused}, {"resumed", receipt(resumed, presentation)}};
}

Json run(const std::filesystem::path& project) {
    RuntimeLifecycle runtime;
    LevelSession levels(Project::load(project), runtime);
    runtime.start();
    const auto model = character(levels.assets().resolveReference("assets:/hero.gltf"));
    const auto actor = runtime.entity("hero");
    game::Animator animator{"assets:/motion.json", "run", true};
    animator.locomotion = true;
    animator.crossfade = 0.2F;
    runtime.world().addComponent(actor, animator);
    runtime.world().addComponent(actor, game::AudioSource{"assets:/portal.wav", false, false, 0.5F, true});
    auto& actorAnimator = *runtime.world().tryGet<game::Animator>(actor);
    auto& audio = *runtime.world().tryGet<game::AudioSource>(actor);
    PresentationRuntime presentation(runtime, levels.assets(), false);

    const PreparedAnimationCurve blinkCurve(AnimationCurve{
        {0, static_cast<float>(kStep), static_cast<float>(2 * kStep), 0.12F},
        {0, 0.35F, 0.65F, 0}, 1, CurveInterpolation::Linear, false});
    float faceTime = static_cast<float>(kStep);
    const auto publishFace = [&](float mouth, float nod) {
        const auto blink = blinkCurve.sample(faceTime)[0];
        actorAnimator.expression = expressionPoseToJson(expression(model, blink, mouth, nod)).dump();
    };
    publishFace(0.72F, 0.24F);
    presentation.play(actor);
    presentation.update(kStep);
    const auto speech = observe(presentation, model);
    const auto before = receipt(speech, presentation);
    const auto speakingSources = presentation.soundCount();
    const auto speakingEnergy = presentation.mixedEnergy();
    require(speech.frame.clip == 1 && std::abs(speech.pose.local[kHead].rotation[0]) > 0.1F,
        "The speaking gesture and head nod must be active together");
    require(std::abs(speech.pose.morphWeights[kMesh][1] - 0.72F) < kEpsilon &&
        std::abs(speech.pose.morphWeights[kMesh][0] - 0.35F) < kEpsilon &&
        presentation.audioStarts() == 1 && speakingEnergy > 0,
        "The mixer, blink and mouth shape must all be active before interruption");

    // Dialogue interruption publishes all component changes at the same simulation boundary.
    audio.enabled = false;
    actorAnimator.state = "idle";
    publishFace(0, 0);
    presentation.update(0);
    const auto cut = observe(presentation, model);
    const auto interrupted = receipt(cut, presentation);
    require(cut.frame.clip == 0 && cut.frame.previousClip == 1 && cut.frame.blend == 0,
        "The interruption frame must select idle at the start of a crossfade");
    require(cut.pose.local[kBody].translation == speech.pose.local[kBody].translation,
        "The body must preserve its last pose at the interruption boundary");
    require(cut.pose.morphWeights[kMesh][1] == 0 && cut.pose.local[kHead].rotation == model.nodes[kHead].rotation,
        "Neither the mouth shape nor the dialogue nod may remain on the interruption frame");
    require(cut.pose.morphWeights[kMesh][0] == speech.pose.morphWeights[kMesh][0],
        "The active blink must survive the interruption frame");
    require(presentation.soundCount() + 1 == speakingSources,
        "The interruption must release one mixer handle");

    faceTime += static_cast<float>(kStep);
    publishFace(0, 0);
    presentation.update(kStep);
    const auto next = observe(presentation, model);
    const auto nextStep = receipt(next, presentation);
    require(next.frame.blend > 0 && next.frame.blend < 1 &&
        next.pose.local[kBody].translation[0] < cut.pose.local[kBody].translation[0] &&
        std::abs(next.pose.local[kBody].translation[0] - cut.pose.local[kBody].translation[0]) < 0.04F,
        "The next simulation step must blend the body toward idle without a snap");
    require(std::abs(next.pose.morphWeights[kMesh][0] - 0.65F) < kEpsilon &&
        next.pose.morphWeights[kMesh][1] == 0 && presentation.mixedEnergy() == speakingEnergy,
        "The blink must progress while the mouth and audio stay off");

    faceTime += 0.2F;
    publishFace(0, 0);
    presentation.update(0.2);
    const auto idle = observe(presentation, model);
    require(idle.frame.blend == 1 && idle.pose.local[kBody].translation == model.nodes[kBody].translation &&
        idle.pose.morphWeights[kMesh] == std::vector<float>{0, 0},
        "The full idle pose must return after the blink and body fade finish");
    const auto idleReceipt = receipt(idle, presentation);
    return {{"speaking", before}, {"interruption", interrupted}, {"nextStep", nextStep},
        {"idle", idleReceipt}, {"pauseResume", verifyPauseResume(runtime, presentation, model, actor)}};
}
}

int main(int argc, char** argv) {
    if (argc != 2 && argc != 3) return 2;
    try {
        const auto result = run(argv[1]);
        std::cout << result.dump(2) << '\n';
        if (argc == 3) {
            std::ofstream output(argv[2]);
            output << result.dump(2) << '\n';
            if (!output) throw std::runtime_error("Cannot write the speech interruption receipt");
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
