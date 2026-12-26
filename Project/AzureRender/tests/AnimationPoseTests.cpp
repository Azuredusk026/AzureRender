#include "assets/GltfLoader.hpp"
#include "render/DeformedBounds.hpp"
#include "animation/AnimationClipSample.hpp"
#include "animation/ExpressionPose.hpp"
#include "animation/PresentedPose.hpp"
#include "animation/SpringBone.hpp"
#include "runtime/RuntimeSpringBones.hpp"
#include "animation/FootPlant.hpp"
#include "../tools/foot_grounding/FootSole.hpp"
#include "OzzLegFixture.hpp"
#include "scene/TransformMath.hpp"
#include <cstring>
#include <nlohmann/json.hpp>
#include <cmath>
#include <future>
#include <fstream>
#include <iostream>
#include <string_view>
#include <stdexcept>

void check(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
std::string rigidFixture(bool mixedSkin=false, int quantizedDifference=0,
                         bool preserveWeightCodes=false) {
    std::string json=R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":92}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":8},{"buffer":0,"byteOffset":44,"byteLength":24},{"buffer":0,"byteOffset":68,"byteLength":24}],"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},{"bufferView":1,"componentType":5126,"count":2,"type":"SCALAR","min":[0],"max":[2]},{"bufferView":2,"componentType":5126,"count":2,"type":"VEC3"},{"bufferView":3,"componentType":5126,"count":2,"type":"VEC3"}],"meshes":[{"primitives":[{"attributes":{"POSITION":0},"mode":4}]}],"nodes":[{"translation":[2,0,0],"children":[1]},{"mesh":0,"translation":[0,3,0]},{"mesh":0,"translation":[-5,0,0]}],"scenes":[{"nodes":[0,2]}],"scene":0,"animations":[{"samplers":[{"input":1,"output":2},{"input":1,"output":3,"interpolation":"STEP"}],"channels":[{"sampler":0,"target":{"node":0,"path":"translation"}},{"sampler":1,"target":{"node":1,"path":"scale"}}]}]})";
    const float values[]={0,0,0, 1,0,0, 0,1,0, 0,2, 2,0,0, 4,0,0, 1,1,1, 0,0,0};
    std::string binary(reinterpret_cast<const char*>(values),sizeof(values));
    if(mixedSkin) {
        auto source=nlohmann::json::parse(json);
        source["skins"]=nlohmann::json::array({{{"joints",{0}}}});
        source["nodes"][2]["skin"]=0;
        source["bufferViews"].push_back({{"buffer",0},{"byteOffset",92},{"byteLength",12}});
        const bool quantized=quantizedDifference!=0;
        source["bufferViews"].push_back({{"buffer",0},{"byteOffset",104},
                                         {"byteLength",quantized?24:48}});
        source["accessors"].push_back({{"bufferView",4},{"componentType",5121},{"count",3},{"type","VEC4"}});
        source["accessors"].push_back({{"bufferView",5},{"componentType",quantized?5123:5126},
                                      {"count",3},{"type","VEC4"}});
        if(quantized)source["accessors"][5]["normalized"]=true;
        auto& primitive=source["meshes"][0]["primitives"][0];
        primitive["attributes"]["JOINTS_0"]=4;
        primitive["attributes"]["WEIGHTS_0"]=5;
        if(preserveWeightCodes)primitive["extras"]["azurePreserveSkinWeightCodes"]=true;
        binary.append(12,'\0');
        if(quantized) {
            const auto remainder=static_cast<std::uint16_t>(32767+quantizedDifference);
            const std::uint16_t weights[]={32768,remainder,0,0,32768,remainder,0,0,32768,remainder,0,0};
            binary.append(reinterpret_cast<const char*>(weights),sizeof(weights));
        } else {
            const float weights[]={1,0,0,0,1,0,0,0,1,0,0,0};
            binary.append(reinterpret_cast<const char*>(weights),sizeof(weights));
        }
        source["buffers"][0]["byteLength"]=binary.size();json=source.dump();
    }
    while(json.size()%4)json+=' ';
    std::string result;
    const auto append=[&](std::uint32_t word){result.append(reinterpret_cast<const char*>(&word),4);};
    append(0x46546c67);append(2);append(static_cast<std::uint32_t>(28+json.size()+binary.size()));
    append(static_cast<std::uint32_t>(json.size()));append(0x4e4f534a);result+=json;
    append(static_cast<std::uint32_t>(binary.size()));append(0x004e4942);result+=binary;
    return result;
}
void samplePoseReport(const char* model, const char* request, const char* output) {
    const auto asset = loadGltfAsset(model);
    std::ifstream input(request);
    nlohmann::json samples;
    input >> samples;
    check(samples.is_array() && !samples.empty() && samples.size() <= 512, "Expected a bounded pose request");
    auto report = nlohmann::json::array();
    for (const auto& sample : samples) {
        const auto pose = sampleAnimationPose(asset, sample.at("clip").get<std::uint32_t>(),
            sample.at("time").get<float>(), sample.at("loop").get<bool>());
        report.push_back(pose.nodeWorldMatrices);
    }
    std::ofstream result(output);
    result << report.dump() << '\n';
    check(static_cast<bool>(result), "Could not write sampled world matrices");
}

void checkMaskedClipPose() {
    using namespace azurerender;
    auto model = loadEmbeddedGltfAsset(rigidFixture(), true);
    model.nodes[0].name = "root";
    model.nodes[1].name = "arm";
    model.nodes[2].name = "sibling";
    const PreparedAssetAnimations prepared(model);
    NodeAnimationFrame frame;
    frame.time = .5;
    frame.loop = false;
    auto layer = std::make_shared<AnimationClipLayer>();
    layer->id = "root-motion-study";
    layer->bones = {"root"};
    layer->weight = .5F;
    layer->loop = false;
    frame.clipLayers = {{layer, 2.5}};
    validateMaskedAnimationLayers(model, frame.clipLayers);
    const auto base = sampleAnimationPose(model, 0, .5F, false, &prepared);
    const auto held = samplePresentedAnimationPose(model, frame, &prepared);
    LayerPathCache cache;
    const auto cached = samplePresentedAnimationPose(model, frame, &prepared, &cache);
    check(cached.nodeWorldMatrices==held.nodeWorldMatrices,"Cached layer paths must preserve pose");
    const auto* const paths = cache.paths(model).data();
    const auto other = loadEmbeddedGltfAsset(rigidFixture(), true);
    bool rejectedCache = false;
    try { (void)cache.paths(other); } catch (const std::invalid_argument&) { rejectedCache = true; }
    check(rejectedCache && cache.paths(model).data()==paths,"A cache cannot cross skeleton bindings");
    layer->bones={"sibling"};
    const auto changed = samplePresentedAnimationPose(model,frame,&prepared,&cache);
    check(changed.nodeWorldMatrices==samplePresentedAnimationPose(model,frame,&prepared).nodeWorldMatrices,
          "Changing a mask must still resolve the new bone names");
    layer->bones={"root"};
    check(std::abs(held.local[0].translation[0] - 3.25F) < 1e-5F,
          "An independently held sample must apply its half-weight transform");
    check(held.local[1].scale == base.local[1].scale && held.local[2].translation == base.local[2].translation,
          "The overlay must preserve unmasked local transforms");
    check(std::abs(held.nodeWorldMatrices[1][12] - 3.25F) < 1e-5F,
          "A masked parent must still move its visible descendants");
    layer->loop = true;
    const auto looped = samplePresentedAnimationPose(model, frame, &prepared);
    check(looped.local[0].translation == base.local[0].translation, "The overlay applies its own loop flag");
    layer->weight = 0;
    check(samplePresentedAnimationPose(model, frame, &prepared).nodeWorldMatrices == base.nodeWorldMatrices,
          "A zero-weight layer must leave the base pose unchanged");
    layer->bones = {"root/missing"};
    bool rejected = false;
    try { validateMaskedAnimationLayers(model, frame.clipLayers); }
    catch (const std::invalid_argument&) { rejected = true; }
    check(rejected, "The model binding must reject a missing bone even when the layer is disabled");
}

void checkMaskedMorphPose() {
    using namespace azurerender;
    auto asset = loadEmbeddedGltfAsset(rigidFixture(), true);
    asset.nodes[0].name = "root";
    asset.nodes[1].name = "arm";
    asset.nodes[2].name = "sibling";
    asset.defaultMorphWeights = {{.2F, .1F}, {.7F, .9F}, {.4F, .6F}};
    auto& clip = asset.animations.front();
    AssetAnimationSampler morph;
    morph.curve = {{0, 2}, {.1F, .4F, .9F, .6F}, 2};
    clip.channels.push_back({static_cast<std::uint32_t>(clip.samplers.size()), 0, AssetAnimationPath::Weights});
    clip.samplers.push_back(std::move(morph));
    const PreparedAssetAnimations prepared(asset);

    auto pose = bindAnimationPose(asset);
    pose.morphWeights[0] = {.4F, .8F};
    pose.morphWeights[1] = {.3F, .2F};
    auto layer = std::make_shared<AnimationClipLayer>();
    layer->id = "additive-face";
    layer->bones = {"root", "root/arm"};
    layer->blendMode = AnimationClipLayerBlend::Additive;
    layer->weight = .5F;
    layer->loop = false;
    applyMaskedAnimationLayers(asset, pose, {{layer, 1.5}}, &prepared);
    check(std::abs(pose.morphWeights[0][0] - .7F) < 1e-5F &&
          std::abs(pose.morphWeights[0][1] - .875F) < 1e-5F,
          "An additive layer must apply authored morph deltas to the base weights");
    check(pose.morphWeights[1] == MorphWeightState{.3F, .2F} &&
          pose.morphWeights[2] == asset.defaultMorphWeights[2],
          "A layer must preserve morph weights on nodes without an authored weight track");
}

void checkMaskedOpacityPose() {
    using namespace azurerender;
    auto asset = loadEmbeddedGltfAsset(rigidFixture(), true);
    asset.nodes[0].name = "root";
    asset.nodes[1].name = "arm";
    asset.nodes[2].name = "sibling";
    auto& clip = asset.animations.front();
    AssetAnimationSampler fade;
    fade.curve = {{0, 2}, {1.F, 0.F}, 1};
    const auto sampler = static_cast<std::uint32_t>(clip.samplers.size());
    clip.samplers.push_back(std::move(fade));
    for (auto node : {0U, 2U}) clip.channels.push_back({sampler, node, AssetAnimationPath::Opacity});
    const PreparedAssetAnimations prepared(asset);
    auto layer = std::make_shared<AnimationClipLayer>();
    layer->id = "visibility";
    layer->bones = {"root", "root/arm"};
    layer->loop = false;
    auto pose = bindAnimationPose(asset);
    pose.local[0].opacity = .75F;
    pose.local[1].opacity = .5F;
    pose.local[2].opacity = .25F;
    layer->weight = .5F;
    applyMaskedAnimationLayers(asset, pose, {{layer, 2}}, &prepared);
    check(pose.local[0].opacity == .375F && pose.nodeWorldOpacities[1] == .1875F,
          "Override opacity must blend from the current local value before hierarchy resolution");
    check(pose.local[1].opacity == .5F && pose.nodeWorldOpacities[2] == .25F,
          "Masks preserve unauthored opacity and ignore unselected authored tracks");
    layer->weight = 1;
    applyMaskedAnimationLayers(asset, pose, {{layer, 2}}, nullptr);
    check(pose.local[0].opacity == 0 && pose.nodeWorldOpacities[1] == 0,
          "A full override must hide descendants exactly, including without a prepared cache");
    layer->blendMode = AnimationClipLayerBlend::Additive;
    layer->referenceSeconds = 2;
    layer->weight = .5F;
    applyMaskedAnimationLayers(asset, pose, {{layer, 1}}, &prepared);
    check(pose.local[0].opacity == .25F && pose.nodeWorldOpacities[1] == .125F,
          "Additive opacity uses a weighted delta from the reference time");
    layer->weight = 1;
    applyMaskedAnimationLayers(asset, pose, {{layer, 0}}, &prepared);
    check(pose.nodeWorldOpacities[0] == 1, "Positive opacity deltas must saturate at one");
    pose.local[0].opacity = .25F;
    layer->referenceSeconds = 0;
    applyMaskedAnimationLayers(asset, pose, {{layer, 2}}, &prepared);
    check(pose.nodeWorldOpacities[0] == 0, "Negative opacity deltas must saturate at zero");
    layer->bones = {"sibling"};
    layer->blendMode = AnimationClipLayerBlend::Override;
    pose.local[2].translation[0] = 7.F;
    applyMaskedAnimationLayers(asset, pose, {{layer, 2}}, &prepared);
    check(pose.nodeWorldOpacities[2] == 0 && pose.nodeWorldMatrices[2][12] == 7.F,
          "An opacity-only channel must preserve an animated attachment transform");
}

void checkAdditiveClipPose() {
    using namespace azurerender;
    auto model = loadEmbeddedGltfAsset(rigidFixture(), true);
    model.nodes[0].name = "root";
    model.nodes[1].name = "arm";
    model.nodes[2].name = "sibling";
    auto& clip = model.animations.front();
    constexpr auto halfTurn = .707106781F;
    AssetAnimationSampler rotation;
    rotation.inputTimes = {0, 2};
    rotation.outputValues = {{halfTurn, 0, 0, halfTurn}, {.5F, .5F, .5F, .5F}};
    clip.channels.push_back({static_cast<std::uint32_t>(clip.samplers.size()), 0, AssetAnimationPath::Rotation});
    clip.samplers.push_back(std::move(rotation));
    const PreparedAssetAnimations prepared(model);

    auto base = bindAnimationPose(model);
    base.local[0].translation[0] = 6;
    base.local[0].rotation = {0, 0, halfTurn, halfTurn};
    base.local[1].scale = {2, 2, 2};
    resolveAssetPose(model, base);
    auto layer = std::make_shared<AnimationClipLayer>();
    layer->id = "additive-study";
    layer->bones = {"root", "root/arm"};
    layer->blendMode = AnimationClipLayerBlend::Additive;
    layer->referenceSeconds = 1;
    layer->weight = .5F;
    layer->loop = false;
    const std::vector<AnimationClipLayerFrame> layers{{layer, 2}};
    validateMaskedAnimationLayers(model, layers);
    auto pose = base;
    applyMaskedAnimationLayers(model, pose, layers, &prepared);
    const auto near = [](float actual, float expected) { return std::abs(actual - expected) < 1e-5F; };
    check(near(pose.local[0].translation[0], 6.5F) && near(pose.local[1].scale[0], 1.5F),
          "An additive mask applies weighted translation and scale offsets to the existing pose");
    constexpr auto sinHalfDelta = .195090322F;
    constexpr auto cosHalfDelta = .980785280F;
    const auto& q = pose.local[0].rotation;
    check(near(q[0], -halfTurn * sinHalfDelta) && near(q[1], halfTurn * sinHalfDelta) &&
          near(q[2], halfTurn * cosHalfDelta) && near(q[3], halfTurn * cosHalfDelta),
          "The weighted reference-relative rotation is composed in the base pose's local space");
    check(pose.nodeWorldMatrices[2] == base.nodeWorldMatrices[2] &&
          pose.nodeWorldMatrices[1] != base.nodeWorldMatrices[1],
          "Additive masks preserve an unmasked sibling and resolve affected descendants");

    layer->referenceSeconds = 2;
    layer->loop = true;
    validateMaskedAnimationLayers(model, layers);
    pose = base;
    applyMaskedAnimationLayers(model, pose, layers, &prepared);
    check(near(pose.local[0].translation[0], 5), "The additive reference stays fixed at the end of a looping clip");
    layer->weight = 0;
    pose = base;
    applyMaskedAnimationLayers(model, pose, layers, &prepared);
    check(pose.nodeWorldMatrices == base.nodeWorldMatrices, "A disabled additive layer preserves the pose exactly");
    layer->referenceSeconds = 2.01F;
    bool rejected = false;
    try { validateMaskedAnimationLayers(model, layers); }
    catch (const std::invalid_argument&) { rejected = true; }
    check(rejected, "An additive reference outside the clip must fail model binding");
}


void checkFootPlantReach() {
    using namespace azurerender;
    using namespace azurerender::internal;
    LoadedAsset asset;
    asset.nodes.resize(3);
    asset.nodes[0].translation = {.13F,.88F,0};
    asset.nodes[1].parent = 0;
    asset.nodes[1].translation = {0,-.4F,0};
    asset.nodes[2].parent = 1;
    asset.nodes[2].translation = {0,-.4F,0};
    const auto bind = bindAnimationPose(asset);
    constexpr std::array<std::size_t,3> joints{0,1,2};
    constexpr double delta = 1.0 / 60.0;
    FootPlantSettings settings;
    settings.releaseSeconds = .11F;
    settings.overreachReleaseSeconds = .22F;
    const auto advance = [&](FootPlantState& state, const AssetPose& pose, const Matrix4& model,
                             float confidence, std::optional<Vector3> floor = {}) {
        const auto ankle = transformPosition(model,foot_plant::origin(pose.nodeWorldMatrices[joints.back()]));
        auto locked = state.anchor;
        locked[1] += .0005F;
        const bool anchorInReach = !state.planted || foot_plant::canReachAnchor(pose,joints,model,locked);
        return advanceFootPlant(state,ankle,floor,confidence,true,delta,settings,false,anchorInReach);
    };

    FootPlantState stairs;
    const auto up = scene::composeTrs({0,.11F,-.10F},{0,24,0},{1.1F,.9F,1});
    auto tread = transformPosition(up,foot_plant::origin(bind.nodeWorldMatrices[2]));
    tread[1] += .04F;
    const auto landed = advance(stairs,bind,up,1,tread);
    const auto above = scene::composeTrs({0,.125F,-.12F},{0,24,0},{1.1F,.9F,1});
    const auto held = advance(stairs,bind,above,1);
    check(landed && landed->position == tread && held && held->weight == 1 &&
          held->position == tread && stairs.planted,
          "A reachable higher tread keeps the anchor through the next body step");
    auto stepPose = bind;
    const std::array<Vector3,2> axes{{{1,0,0},{0,1,0}}};
    check(foot_plant::constrainLeg(asset,stepPose,joints,above,*held,axes) &&
          vectorLength(subtract(transformPosition(above,foot_plant::origin(stepPose.nodeWorldMatrices[2])),tread))<1e-4F,
          "A reachable tread is solved in model space with non-uniform actor scale");

    FootPlantState oldLock;
    const Vector3 anchor{.13F,.090075F,-.000449F};
    const auto flat = advance(oldLock,bind,scene::identityMatrix(),1,anchor);
    check(flat && flat->weight==1 && oldLock.planted,
          "The flat stance acquires a reachable anchor before entering the ramp");
    const std::array<std::array<float,5>,5> rampFrames{{
        {.002176F,-.366453F,.889728F,-.160466F,1.F},
        {.003624F,-.399604F,.892777F,-.220493F,1.F},
        {.005071F,-.432755F,.894939F,-.277170F,1.F},
        {.006518F,-.465906F,.896383F,-.330806F,.087537F},
        {.007966F,-.499057F,.896967F,-.380224F,.074938F},
    }};
    std::array<float,5> weights{};
    bool earlyRelease = false;
    for (std::size_t i=0; i<rampFrames.size(); ++i) {
        const auto [y,z,hipY,pitch,confidence] = rampFrames[i];
        auto pose = bind;
        pose.local[0].translation[1] = hipY;
        pose.local[0].rotation = {std::sin(pitch*.5F),0,0,std::cos(pitch*.5F)};
        resolveAssetPose(asset,pose);
        const auto model = scene::composeTrs({0,y,z},{0,0,0},{1,1,1});
        if (i==2) {
            const auto hip = transformPosition(model,foot_plant::origin(pose.nodeWorldMatrices[0]));
            const auto ankle = transformPosition(model,foot_plant::origin(pose.nodeWorldMatrices[2]));
            check(vectorLength(subtract(hip,anchor))>.91F &&
                  vectorLength(subtract(ankle,anchor))<settings.maximumCorrection,
                  "Ramp frame 35 exceeds hip reach while remaining inside the ankle offset threshold");
        }
        const auto target = advance(oldLock,pose,model,confidence);
        weights[i] = target ? target->weight : 0.F;
        if (i==0) {
            earlyRelease = !oldLock.planted && oldLock.requireSwing;
            check(target && vectorLength(subtract(target->position,anchor))<1e-6F,
                  "Release starts from the previous support anchor");
        }
    }
    std::cout << "Ramp 33-37 support weights:";
    for (float weight : weights) std::cout << ' ' << weight;
    std::cout << '\n';
    check(earlyRelease, "An unreachable ramp anchor enters overreach release before the walking phase ends");
    for (std::size_t i=0; i<weights.size(); ++i)
        check(std::abs(weights[i] - (1.F-static_cast<float>((i+1)*delta/settings.overreachReleaseSeconds)))<1e-5F,
              "The overreach weight fades continuously across the authored phase boundary");
}

void checkSaturatedPlanarSupport() {
    using namespace azurerender;
    using namespace azurerender::internal;
    const std::array<Vector3, 6> outsole{{
        {-.12F,.70F,-.07F},{.12F,.70F,-.07F},{-.12F,.70F,.07F},{.12F,.70F,.07F},
        {-.04F,.70F,0.F},{.04F,.70F,0.F},
    }};
    const auto ramp = [](const Vector3& point) -> std::optional<float> {
        return .74F+.6F*point[0];
    };
    std::array<float,outsole.size()> heights{};
    for (std::size_t i=0; i<outsole.size(); ++i) heights[i]=*ramp(outsole[i]);
    check(supportPatchLift(outsole,.06F,0,ramp)==.06F,"The vertical correction saturates on this incline");
    const auto surface=fitPlanarSoleSupport(outsole,heights,.7071F);
    check(surface.has_value(),"The whole outsole is supported by one walkable incline");
    const float applied=surface->apply({0,.81F,0})[1]-.81F;
    auto result=outsole;
    for (auto& point : result) point=surface->apply(point);
    float clearance=1;
    for (const auto& point : result) clearance=std::min(clearance,point[1]-*ramp(point));
    std::cout << "Supported incline clearance (m): " << clearance << ", vertical correction: " << applied << '\n';
    check(applied<=.060001F && clearance>=-.002F && clearance<=.01F,
        "A continuous incline keeps a locked sole clear within the vertical correction budget");
    heights[0] += .045F;
    check(!fitPlanarSoleSupport(outsole,heights,.7071F),"A discontinuous tread is not fit as a ramp");
    heights[0] -= .045F;
    check(!fitPlanarSoleSupport(outsole,heights,.95F),"A nonwalkable incline is not fit as support");
}

void checkCorrectedReachAndRelease() {
    using namespace azurerender;
    using namespace azurerender::internal;
    constexpr Vector3 anchor{0,.05F,0};
    constexpr Vector3 corrected{0,.11F,0};
    constexpr std::array<std::size_t,3> joints{0,1,2};
    constexpr double step=1.0/60.0;
    LoadedAsset asset;
    asset.nodes.resize(3);
    asset.nodes[0].translation={0,.88F,0};
    asset.nodes[1].parent=0;
    asset.nodes[1].translation={0,-.4F,0};
    asset.nodes[2].parent=1;
    asset.nodes[2].translation={0,-.4F,0};
    auto pose=bindAnimationPose(asset);
    const auto identity=scene::identityMatrix();
    FootPlantSettings settings;
    settings.releaseSeconds=.11F;
    settings.overreachReleaseSeconds=.22F;
    FootPlantState fresh;
    auto acquired=advanceFootPlant(fresh,{0,.04F,0},anchor,1.F,true,step,settings);
    check(acquired && fresh.planted,"The test stance starts locked on the authored surface");
    const auto animated=foot_plant::origin(pose.nodeWorldMatrices[2]);
    const auto legacyReach=foot_plant::canReachAnchor(pose,joints,identity,anchor);
    const auto appliedReach=foot_plant::canReachAnchor(pose,joints,identity,corrected);
    check(!legacyReach && appliedReach,"The raised target fits the same leg that cannot reach the raw lock");
    fresh.anchor=corrected;
    auto keep=fresh;
    auto held=advanceFootPlant(keep,animated,{},1.F,true,step,settings,false,appliedReach);
    auto release=fresh;
    auto faded=advanceFootPlant(release,animated,{},1.F,true,step,settings,false,false);
    const bool stillLocked=held && held->weight==1.F && keep.planted;
    const bool continuous=faded && !release.planted && faded->weight<1.F && faded->weight>0.F &&
        vectorLength(subtract(faded->position,corrected))<1e-6F;
    std::cout << "Corrected reach retained: " << stillLocked
        << "; first release target Y: " << (faded ? faded->position[1] : -1.F) << '\n';
    check(stillLocked && continuous,"Reach and first release both use the actual corrected support target");
}

void checkContinuedPlanarFootSupport() {
    using namespace azurerender;
    using namespace azurerender::internal;
    const std::array<Vector3, 4> points{{
        {-.1F,.701F,-.07F},{.1F,.821F,-.07F},{-.1F,.701F,.07F},{.1F,.821F,.07F}
    }};
    const auto plane = [](const Vector3& point) { return .76F+.6F*point[0]; };
    const auto verify = [&](int condition) {
        const auto surface = [&](const Vector3& point) -> std::optional<float> {
            if (condition==1 && point[0]<0) return {};
            if (condition==2 && point[0]<0) return plane(point)+.045F;
            return plane(point);
        };
        return confirmPlanarSoleSupport(points,surface,plane);
    };
    const bool samePlane=verify(0);
    const bool crossesSeam=verify(2);
    const bool losesSurface=verify(1);
    std::cout << "Held same plane: " << samePlane << "; seam: " << crossesSeam << "; lost: " << losesSurface << '\n';
    check(samePlane && !crossesSeam && !losesSurface,
        "A reachable held plane survives capsule rise while a lost or changed plane falls back");
}

void checkSpringBoneDynamics() {
    using namespace azurerender;
    using namespace azurerender::internal;
    const auto identity = scene::identityMatrix();
    const Vector3 pivot{0,0,0}, rest{0,-.45F,.1F};
    SpringBoneSettings settings;
    settings.gravity = {};
    const std::vector<SpringBoneCapsule> capsules{
        {{.03F,-.8F,.1F},{.03F,.2F,.1F},.07F},
        {{-.2F,-.45F,.1F},{-.2F,-.45F,.1F},.06F}};
    SpringBoneTail colliding{rest,rest};
    const auto collision = spring_bone::integrate(colliding,pivot,rest,settings,capsules,identity);
    check(collision.contacts > 0 && collision.clearance >= -.00005F,
          "Spring bone must resolve contact with the capsule and preserve clearance");
    check(std::abs(vectorLength(collision.tail) - vectorLength(rest)) < 1e-6F,
          "Spring bone contact must preserve the segment length");

    const auto sweep = [&](unsigned hz, float inertia) {
        SpringBoneClock clock;
        SpringBoneTail particle{rest,rest};
        auto tune = settings;
        tune.inertia = inertia;
        tune.damping = 13;
        double time = 0;
        float widest = 0;
        float previousX = 0;
        unsigned steps = 0;
        for (unsigned frame = 0; frame < 2 * hz; ++frame) {
            const double delta = 1. / hz;
            steps += clock.advance(delta,[&](float alpha) {
                const double moment = time + alpha*delta;
                const auto x = static_cast<float>(3 * std::clamp(moment - .2,0.,.4));
                spring_bone::integrate(particle,pivot,rest,tune,{},translation(previousX-x,0,0));
                previousX = x;
                widest = std::max(widest,std::abs(particle.current[0]));
            });
            time += delta;
        }
        check(steps == 240 && clock.remainder < 1e-8,"Fixed spring clock must consume 240 steps");
        return std::pair{widest,particle.current};
    };
    const auto low = sweep(30,.85F), high = sweep(60,.85F), uncoupled = sweep(60,0);
    check(low.first > .05F && std::abs(low.second[0]) < .004F,
          "Spring bone must show inertial drag and settle after an abrupt stop");
    check(std::abs(low.first-high.first) < 1e-5F && vectorLength(subtract(low.second,high.second)) < 1e-5F,
          "Spring motion must be invariant to frame subdivisions for a shared motion input");
    check(uncoupled.first == 0 && uncoupled.second == rest,
          "A spring with zero inertia must follow a translate-only character");
    SpringBoneClock clock;
    unsigned updates = 0;
    check(clock.advance(0,[&](float){++updates;}) == 0 && updates == 0,
          "A paused spring clock must not advance");
}

void checkSpringBoneGroupsAndScale() {
    using namespace azurerender;
    // Build a minimal valid glTF with 10 independent 4-bone chains (30 controlled joints, exceeding old 8/24 cap)
    // plus two collider anchor bones ("lower_anchor" and "upper_anchor").
    nlohmann::json nodes = nlohmann::json::array();
    nodes.push_back({{"name", "root"}, {"children", nlohmann::json::array()}});
    nodes.push_back({{"name", "lower_anchor"}, {"translation", {0.0, -0.35, 0.0}}});
    nodes.push_back({{"name", "upper_anchor"}, {"translation", {0.0, -0.35, 0.0}}});
    nodes[0]["children"].push_back(1);
    nodes[0]["children"].push_back(2);
    nlohmann::json chains = nlohmann::json::array();
    for (int c = 0; c < 10; ++c) {
        const int base = static_cast<int>(nodes.size());
        nodes[0]["children"].push_back(base);
        nlohmann::json bones = nlohmann::json::array();
        std::string path = "root";
        for (int s = 0; s < 4; ++s) {
            const std::string bname = "chain" + std::to_string(c) + "_b" + std::to_string(s);
            nlohmann::json n = {{"name", bname}, {"translation", {0.0, s == 0 ? 0.0 : -0.15, 0.0}}};
            if (s < 3) n["children"] = {base + s + 1};
            nodes.push_back(n);
            path += "/" + bname;
            bones.push_back(path);
        }
        nlohmann::json entry = {{"id", "c" + std::to_string(c)}, {"bones", bones}, {"radius", 0.03}};
        if (c == 0) entry["colliderGroups"] = {"lower"};
        else if (c == 1) entry["colliderGroups"] = {"upper"};
        // c >= 2 omit colliderGroups -> backward-compatible collision against all colliders
        chains.push_back(entry);
    }
    // Minimal 1-triangle mesh (3x VEC3 float32 = 36 bytes, base64-embedded) so loadGltfAsset accepts the fixture.
    nodes[0]["mesh"] = 0;
    const nlohmann::json gltf = {
        {"asset", {{"version", "2.0"}}},
        {"buffers", {{{"uri", "data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA"}, {"byteLength", 36}}}},
        {"bufferViews", {{{"buffer", 0}, {"byteOffset", 0}, {"byteLength", 36}}}},
        {"accessors", {{{"bufferView", 0}, {"componentType", 5126}, {"count", 3}, {"type", "VEC3"}, {"min", {0, 0, 0}}, {"max", {1, 1, 0}}}}},
        {"meshes", {{{"primitives", {{{"attributes", {{"POSITION", 0}}}, {"mode", 4}}}}}}},
        {"nodes", nodes},
        {"scenes", {{{"nodes", {0}}}}},
        {"scene", 0}
    };
    const std::string tempPath = "spring_group_scale_test.gltf";
    { std::ofstream out(tempPath); out << gltf.dump(); }
    const auto cleanup = [&] { std::remove(tempPath.c_str()); };
    try {
        const nlohmann::json cfg = {
            {"schemaVersion", 1},
            {"chains", chains},
            {"colliders", {
                {{"bone", "root/lower_anchor"}, {"group", "lower"}, {"start", {0.0, 0.0, 0.0}}, {"end", {0.0, -0.2, 0.0}}, {"radius", 0.12}},
                {{"bone", "root/upper_anchor"}, {"group", "upper"}, {"start", {0.0, 0.0, 0.0}}, {"end", {0.0, -0.2, 0.0}}, {"radius", 0.12}}
            }}
        };
        RuntimeSpringBones springs(cfg);
        springs.bind(tempPath);
        NodeAnimationFrame frame;
        springs.update(frame, scene::identityMatrix(), 0.0, true);
        const auto& joints = springs.observation().at("joints");
        check(joints.size() == 30, "Ten 4-bone chains must emit thirty spring bone observations");
        bool sawLower = false, sawUpper = false;
        for (const auto& row : joints) {
            if (row.at("chain") == "c0") {
                check(row.at("nearestCollider") == "root/lower_anchor", "Lower chain must only collide with lower group");
                sawLower = true;
            }
            if (row.at("chain") == "c1") {
                check(row.at("nearestCollider") == "root/upper_anchor", "Upper chain must only collide with upper group");
                sawUpper = true;
            }
            check(row.at("lengthError").get<float>() < 1e-5F, "Fast chain world update must preserve segment length");
        }
        check(sawLower && sawUpper, "Both grouped chains must be observed");
        // Verify validation rejects empty group and duplicate colliderGroups
        bool rejected = false;
        try {
            auto bad = cfg;
            bad["colliders"][0]["group"] = "";
            RuntimeSpringBones invalid(bad);
        } catch (const std::invalid_argument&) { rejected = true; }
        check(rejected, "Empty collider group must be rejected");
        rejected = false;
        try {
            auto bad = cfg;
            bad["chains"][0]["colliderGroups"] = {"lower", "lower"};
            RuntimeSpringBones invalid(bad);
        } catch (const std::invalid_argument&) { rejected = true; }
        check(rejected, "Duplicate chain colliderGroups must be rejected");
    } catch (...) {
        cleanup();
        throw;
    }
    cleanup();
}
void checkSpringBoneReset(const char* assetPath, const char* graphPath) {
    using namespace azurerender;
    using namespace azurerender::internal;
    std::ifstream input(graphPath);
    nlohmann::json graph;
    input >> graph;
    RuntimeSpringBones springs(graph.at("springBones"));
    springs.bind(assetPath);
    const auto observe = [&](RuntimeSpringBones& solver, const Matrix4& model, double delta) {
        NodeAnimationFrame frame;
        frame.loop = true;
        solver.update(frame,model,delta,true);
        check(frame.expression && frame.expression->runtimeBones &&
              !frame.expression->runtimeBones->bones.empty(), "Spring rotations must reach the presented pose");
        return solver.observation();
    };
    const auto start = observe(springs,scene::identityMatrix(),0);
    check(start.at("reset") && start.at("steps") == 0,"Opening a character must seed the rest pose");
    const auto moved = observe(springs,translation(.24F,0,0),1./30.);
    check(!moved.at("reset").get<bool>() && moved.at("steps") == 4,
          "Ordinary movement must advance the existing spring chain");
    const auto teleport = observe(springs,translation(4,0,0),1./60.);
    check(teleport.at("reset") && teleport.at("steps") == 0,"Teleport must clear prior Verlet positions");
    check(teleport.at("joints") == start.at("joints"),"Teleport must restart without inherited motion");
    RuntimeSpringBones reloaded(graph.at("springBones"));
    reloaded.bind(assetPath);
    const auto reopened = observe(reloaded,translation(4,0,0),0);
    check(reopened == teleport,"Reopening must start from the same resolved pose as a reset");
}
int main(int argc, char** argv) {
    try {
        if (argc==2 && std::string_view(argv[1])=="--continued-support") {
            checkContinuedPlanarFootSupport();
            checkCorrectedReachAndRelease();
            return 0;
        }
        if (argc==2 && std::string_view(argv[1])=="--locked-slope") {
            checkSaturatedPlanarSupport();
            return 0;
        }
        if (argc==2 && std::string_view(argv[1])=="--support-release") {
            checkCorrectedReachAndRelease();
            return 0;
        }
        if (argc == 5 && std::string(argv[1]) == "--sample") {
            samplePoseReport(argv[2], argv[3], argv[4]);
            return 0;
        }
        if (argc == 4 && std::string_view(argv[1]) == "--spring-reset") {
            checkSpringBoneReset(argv[2], argv[3]);
            return 0;
        }
        if (argc != 1) return 2;
        using namespace azurerender;
        using namespace azurerender::internal;
        checkSpringBoneDynamics();
        checkSpringBoneGroupsAndScale();
        checkMaskedClipPose();
        checkMaskedMorphPose();
        checkMaskedOpacityPose();
        checkAdditiveClipPose();
        checkFootPlantReach();
        checkSaturatedPlanarSupport();
        checkCorrectedReachAndRelease();
        checkContinuedPlanarFootSupport();
        FootPlantState foot;
        const auto lock = advanceFootPlant(foot, {0, .15F, 0}, Vector3{0, .15F, 0}, .85F, true, .016);
        check(lock && lock->weight == 1 && foot.planted, "Support acquires a world-space anchor");
        const auto movingSupport = advanceFootPlant(foot, {.1F, .15F, 0}, {}, .85F, true, .016);
        check(movingSupport && movingSupport->position == lock->position, "A planted foot retains its anchor during root motion");
        const auto release = advanceFootPlant(foot, {.15F, .16F, 0}, {}, .15F, true, .02);
        check(release && !foot.planted && release->weight < 1, "Swing releases the lock with a fade");
        const auto nextSwing = advanceFootPlant(foot, {.20F, .16F, 0}, {}, .15F, true, .01);
        check(nextSwing && std::abs(nextSwing->position[0]-.05F)<1e-6F,
              "Swing fades the last support correction while continuing the sampled movement");
        check(!advanceFootPlant(foot, {.15F, .20F, 0}, {}, 0, true, .1), "Swing returns to the authored pose");
        check(!advanceFootPlant(foot, {0, 0, 0}, Vector3{0, 0, 0}, 1, false, .016), "Airborne feet cannot acquire an anchor");
        static_cast<void>(advanceFootPlant(foot, {0, 0, 0}, Vector3{0, 0, 0}, 1, true, .016));
        check(!advanceFootPlant(foot, {.4F, 0, 0}, Vector3{.4F, 0, 0}, 1, true, .1),
              "An overextended leg refuses to re-anchor during the same moving contact phase");
        check(advanceFootPlant(foot, {.4F, 0, 0}, Vector3{.4F, 0, 0}, 1, true, .016, {}, true).has_value(),
              "After stopping the foot can plant again without waiting for a new walking phase");
        FootPlantSettings releaseSettings;
        releaseSettings.overreachReleaseSeconds = .25F;
        FootPlantState overreach;
        static_cast<void>(advanceFootPlant(overreach, {}, Vector3{}, 1, true, .016, releaseSettings));
        const auto extended = advanceFootPlant(overreach, {.32F,0,0}, {}, 1, true, .05, releaseSettings);
        check(extended && !overreach.planted && std::abs(extended->weight-.8F)<1e-6F,
              "Overreach uses its own fade while a sampled stance is still active");
        FootPlantState phaseEnd;
        static_cast<void>(advanceFootPlant(phaseEnd, {}, Vector3{}, 1, true, .016, releaseSettings));
        const auto normal = advanceFootPlant(phaseEnd, {.1F,0,0}, {}, 0, true, .015, releaseSettings);
        check(normal && std::abs(normal->weight-.8F)<1e-6F, "Phase release keeps the ordinary fade");
        FootPlantState touchdown;
        const Vector3 high{0,.338F,0};
        check(!advanceFootPlant(touchdown,high,footSupportTarget(high,-.26F),1,true,1./30) &&
              !touchdown.planted, "Do not capture a floating ankle from a still-blended landing");
        const Vector3 low{0,.11F,0};
        check(advanceFootPlant(touchdown,low,footSupportTarget(low,-.03F),1,true,1./30) &&
              std::abs(touchdown.anchor[1]-.08F)<1e-6F, "Capture real contact on the next supported frame");
        check(!footSupportTarget(high,-.0701F) && footSupportTarget(low,-.07F) &&
              std::abs((*footSupportTarget(low,.15F))[1]-.18F)<1e-6F, "Initial contact limits");
        const auto knee = foot_plant::solveTwoBoneKnee({0, 1, 0}, {0, .55F, .2F}, {0, .1F, 0}, {.18F, .18F, .2F});
        check(knee && std::abs(vectorLength(subtract(knee->knee, {0, 1, 0})) - std::hypot(.45F,.2F)) < 1e-4F
                   && std::abs(vectorLength(subtract(knee->ankle, knee->knee)) - std::hypot(.45F,.2F)) < 1e-4F,
              "Two-bone solve reaches a different support without stretching the segments");
        LoadedAsset legFixture;
        legFixture.nodes.resize(4);
        legFixture.nodes[0].name = "upper";
        legFixture.nodes[0].translation = {0, .9F, 0};
        legFixture.nodes[1].name = "lower";
        legFixture.nodes[1].parent = 0;
        legFixture.nodes[1].translation = {0, -.42F, .12F};
        legFixture.nodes[2].name = "ankle";
        legFixture.nodes[2].parent = 1;
        legFixture.nodes[2].translation = {0, -.42F, -.12F};
        legFixture.nodes[3].name = "toe";
        legFixture.nodes[3].parent = 2;
        legFixture.nodes[3].translation = {0, -.06F, .13F};
        const auto authored = bindAnimationPose(legFixture);
        const auto untransformedModel = scene::composeTrs({0,0,0}, {0,0,0}, {1,1,1});
        const std::array<Vector3,2> contactAxes{{{1,0,0},{0,1,0}}};
        for (const float offset : {-.002F, 0.F, .002F}) {
            auto opposite = authored;
            const float halfTwist = 1.57079632679F + .5F*offset;
            opposite.local[2].rotation = {std::sin(halfTwist),0,0,std::cos(halfTwist)};
            resolveAssetPose(legFixture,opposite);
            foot_plant::alignAnkle(legFixture,opposite,2,untransformedModel,contactAxes,1.F);
            for (std::size_t axis = 0; axis < contactAxes.size(); ++axis)
                check(vectorLength(subtract(foot_plant::basis(opposite.nodeWorldMatrices[2],axis),contactAxes[axis]))<1e-4F,
                      "A near-opposite planted ankle keeps both contact axes");
        }
        auto corrected = authored;
        const auto model = scene::composeTrs({.14F, 0, -.12F}, {0, 24, 0}, {1, 1, 1});
        const Vector3 target{0, .09F, 0};
        check(foot_plant::constrainLeg(legFixture, corrected, {0,1,2}, model, {target,1}, contactAxes),
              "A rotated actor with a different rig can resolve a planted leg");
        auto bones = std::make_shared<RuntimeBoneLayer>();
        for (std::size_t index = 0; index < 3; ++index)
            bones->bones.push_back({index,legFixture.nodes[index].name,corrected.local[index].rotation});
        ExpressionPose layer;
        layer.runtimeBones = bones;
        const auto presented = applyExpressionPose(legFixture,authored,layer);
        const auto toe = transformPosition(model,foot_plant::origin(presented.nodeWorldMatrices[3]));
        check(vectorLength(subtract(toe,{0,.03F,.13F})) < 1e-4F,
              "The displayed toe remains fixed in world space across actor yaw and translation");
        check(authored.local[0].rotation == std::array<float,4>{0,0,0,1},
              "Support changes leave the shared animation sample immutable");
        LoadedAsset outsole;
        outsole.hasSkin = true;
        outsole.nodes.resize(2);
        outsole.jointNodes = {0,1};
        outsole.inverseBindMatrices = {scene::identityMatrix(),scene::identityMatrix()};
        outsole.vertices.resize(4);
        for (std::size_t i=0;i<outsole.vertices.size();++i) {
            outsole.vertices[i].position = {0, i==0 ? 0.F : i==1 ? .015F : .04F, static_cast<float>(i)};
            outsole.vertices[i].weights = {1,0,0,0};
            if (i==3) outsole.vertices[i].joints[0]=1;
        }
        const auto outsolePose = bindAnimationPose(outsole);
        const auto footprint = bindFootSole(outsole,outsolePose,0,{},.75F,.021F);
        check(footprint.sole == std::vector<std::size_t>{0,1}, "The sole band excludes the upper and the other foot");
        const auto lowest = lowestFootSole(outsole,outsolePose,model,{},footprint.sole);
        check(lowest.index==0 && std::abs(lowest.position[1])<1e-6F,
              "The transformed outsole uses deformed vertices instead of a centroid");
        check(std::abs(supportSoleLift(1.03F,.99F,.06F)-.04F)<1e-6F &&
              supportSoleLift(1.03F,1.04F,.06F)==0,
              "Sole clearance lifts only a penetrating foot toward its sampled surface");
        const SwingSoleSettings swing{.12F,.10F,.05F};
        const auto floor = [](const Vector3& p)->std::optional<float>{return 1.03F+.02F*p[0];};
        const auto ramp = [](const Vector3& p)->std::optional<float>{return 1.03F+.20F*p[0];};
        const auto ledge = [](const Vector3& p)->std::optional<float>{return p[2]<0 ? std::nullopt : std::optional{1.03F};};
        check(std::abs(swingSoleLift({0,.938F,0},swing,floor)-.0925F)<1e-6F,
              "Dynamic sole clearance covers the observed release depth");
        check(swingSoleLift({0,1.031F,0},swing,floor)==0 &&
              swingSoleLift({0,.938F,0},swing,ramp)==0 &&
              swingSoleLift({0,.938F,0},swing,ledge)==0,
              "A clear sole, ramp or incomplete contact patch preserves the incoming pose");
        const std::array<Vector3,2> straddling{{{0,.085F,-.04F},{0,.087F,.04F}}};
        const auto upperEdge = [](const Vector3& point) -> std::optional<float> {
            return point[2]>0 ? std::optional{.16F} : std::nullopt;
        };
        const std::array<Vector3,2> plantedAtStep{{{0,.16F,.01F},{0,.14F,.04F}}};
        const auto levelSole = std::array<Vector3,2>{{{0,.16F,.01F},{0,.16F,.04F}}};
        check(std::abs(supportPatchLift(plantedAtStep,.06F,0,upperEdge)-.0205F)<1e-6F &&
              supportPatchLift(levelSole,.06F,0,upperEdge)==0,
              "A planted shoe clears its penetrating vertex and preserves a level tread contact");
        check(std::abs(supportPatchLift(plantedAtStep,.06F,.05F,upperEdge)-.01F)<1e-6F,
              "The geometric support lift uses only the remaining ankle correction budget");
        LoadedAsset bridgeSole;
        const std::array<Vector3,7> bridgeVertices{{
            {0,0,.15F}, {-.09F,.025F,-.15F}, {.09F,.025F,-.15F},
            {-.09F,.025F,.15F}, {.09F,.025F,.15F}, {0,.00793F,0}, {.09F,.009F,.02F},
        }};
        for (const auto& position : bridgeVertices) {
            bridgeSole.vertices.emplace_back();
            bridgeSole.vertices.back().position = position;
        }
        const std::vector<std::size_t> bridgeIndices{0,1,2,3,4,5,6};
        const auto bridgePatch = soleContactPatch<true>(bridgeSole, AssetPose{}, scene::identityMatrix(), {}, bridgeIndices);
        const auto narrowTread = [](const Vector3& point) -> std::optional<float> {
            return std::abs(point[0]) < .04F && std::abs(point[2]) < .04F ? .02F : 0.F;
        };
        const auto rampSeam = [](const Vector3& point) -> std::optional<float> {
            return point[0] > .07F && std::abs(point[2]) < .045F
                ? .018F + .15F * (point[0] - .07F) : 0.F;
        };
        const auto treadLift = supportPatchLift(bridgePatch, .06F, .044F, narrowTread);
        const auto rampLift = supportPatchLift(bridgePatch, .06F, .044F, rampSeam);
        std::cout << "Regional sole lifts (m): tread=" << treadLift << ", ramp seam=" << rampLift << '\n';
        check(std::abs(treadLift - .01257F) < 1e-6F && std::abs(rampLift - .0125F) < 1e-6F,
              "Support samples actual sole vertices over the narrow tread and ramp seam");
        check(std::abs(swingPatchLift(straddling,swing,upperEdge)-.0735F)<1e-6F,
              "The actual overlapping sole corner clears a ledge even when the lowest corner is beyond it");
        const std::array<Vector3,1> nearRiser{{{.036F,.03F,0}}};
        const std::array<Vector3,1> beyondRiser{{{.10F,.03F,0}}};
        const std::array<Vector3,1> beforeRiser{{{-.03F,.03F,0}}};
        const std::array<Vector3,1> aboveRiser{{{-.03F,.16F,0}}};
        const auto riser = [](const Vector3& origin, const Vector3& move, float radius) {
            // A finite riser at x=.04, from .07 to .13 metres above the lower tread.
            constexpr float x=.04F;
            const float end=origin[0]+move[0];
            if (std::max(origin[0],end)<x-radius || std::min(origin[0],end)>x+radius) return false;
            const float first = move[0] > 0 ? std::clamp((x-radius-origin[0])/move[0],0.F,1.F) : 0.F;
            const float last = move[0] > 0 ? std::clamp((x+radius-origin[0])/move[0],0.F,1.F) : 1.F;
            return origin[1]+first*move[1]-radius<=.13F && origin[1]+last*move[1]+radius>=.07F;
        };
        check(swingStepSweepLift(nearRiser,&nearRiser,.13F,.012F,riser)==.012F,
              "An upward sole sweep beside a riser retains the verified tread lift");
        check(swingStepSweepLift(beyondRiser,&beforeRiser,.13F,.012F,riser)==.012F,
              "A blocked inter-frame sole sweep retains the verified tread lift");
        check(swingStepSweepLift(beyondRiser,&aboveRiser,.13F,.012F,riser)==.13F,
              "An arc above the riser retains the full swing lift");
        check(swingStepSweepLift(nearRiser,&nearRiser,.012F,.012F,riser)==.012F,
              "The verified tread lift stays available on the same tread");
        const std::array<Vector3,5> forecastSole{{{0,.065F,0},{0,.065F,0},{0,.065F,0},{0,.065F,0},{0,.065F,0}}};
        const auto forecastTread = [](const Vector3& point) -> std::optional<float> {
            if (point[0] >= .05F && point[1] < .145F) return .145F;
            return {};
        };
        check(swingStepForecastDepth(forecastSole,{.025F,0,0},swing,forecastTread)==0 &&
              swingStepForecastDepth(forecastSole,{-.075F,0,0},swing,forecastTread)==0 &&
              std::abs(swingStepForecastDepth(forecastSole,{.075F,0,0},swing,forecastTread)-.08F)<1e-6F,
              "Only a stride that reaches the upper tread predicts its full required clearance");
        const std::array<Vector3,1> upperTread{{{.10F,.16F,0}}};
        check(swingStepRaisedPathClear(beforeRiser,upperTread,.15F,riser) &&
              !swingStepRaisedPathClear(nearRiser,upperTread,.15F,riser) &&
              !swingStepRaisedPathClear(beforeRiser,upperTread,.12F,riser),
              "A raised path needs a clear and reachable rise from the last applied sole");
        const std::array<Vector3,1> overLowerTread {{{-.05F,.14F,0}}};
        const std::array<Vector3,1> ontoLowerTread {{{.10F,.03F,0}}};
        const auto overhang = [](const Vector3& from,const Vector3& move,float radius) {
            constexpr float wall=.04F;
            const float end=from[0]+move[0];
            return std::min(from[0],end)<=wall+radius && std::max(from[0],end)>=wall-radius &&
                   std::max(from[1],from[1]+move[1])+radius>=.08F;
        };
        check(swingStepTreadPathClear(overLowerTread,ontoLowerTread,overhang) &&
              !swingStepTreadPathClear(ontoLowerTread,overLowerTread,
                  [](const Vector3&,const Vector3&,float) {return true;}),
              "A lower tread remains reachable by settling before a blocked traverse");
        const std::array<Vector3,1> upperBlocked{{{.075F,.20F,0}}};
        const std::array<Vector3,1> behindFace{{{-.05F,.105F,0}}};
        const auto stackedTreads = [](const Vector3& point,float ceiling) -> std::optional<float> {
            for (const float height : {.25F,.12F})
                if (height<=ceiling && height>=point[1]) return height;
            return {};
        };
        const auto retained = swingStepPriorTread(upperBlocked,.12F,stackedTreads);
        check(retained && std::abs(*retained-.12F)<1e-6F &&
              std::abs(solePatchDepth(behindFace,[&](const Vector3& point) {
                  return stackedTreads(point,*retained+.006F);
              })-.0155F)<1e-6F,
              "A retained prior tread supplies support below an unreachable next step");
        const auto flatOffset=plantedTangentOffset({1,0,0},{0,1,0},.004F,[](const Vector3& offset) {
            const Vector3 heel{-.004F+offset[0],.1213F+offset[1],0};
            const Vector3 toe{.004F+offset[0],.1173F+offset[1],0};
            const float atRiser = heel[1]+(toe[1]-heel[1])*(-heel[0])/(toe[0]-heel[0]);
            return atRiser>.12F && std::abs(offset[1])<1e-6F;
        });
        check(flatOffset && std::abs((*flatOffset)[0]-.0015F)<1e-6F,
              "A planted edge uses the smallest clear offset along the tread");
        const auto slopeNormal=normalize(Vector3{.4F,1,0});
        const auto reverseOffset=plantedTangentOffset({1,0,0},slopeNormal,.003F,[&](const Vector3& offset) {
            return offset[0]<-.001F && std::abs(dot(offset,slopeNormal))<1e-6F;
        });
        check(reverseOffset && (*reverseOffset)[0]<0 && (*reverseOffset)[1]>0,
              "A sloped tread can accept a clear offset on the opposite side");
        check(!plantedTangentOffset({1,0,0},{0,1,0},.001F,[](const Vector3& offset) {
                  return offset[0]>=.0014F;
              }) && !plantedTangentOffset({0,1,0},{0,1,0},.004F,[](const Vector3&) {return true;}),
              "A planted shoe retains its pose when no bounded tangent is feasible");
        std::array<Vector3,5> approaching;
        approaching.fill({0,.14F,-.03F});
        check(swingStepLead(approaching,{0,0,.05F},swing,upperEdge)>.009F &&
              swingStepLead(approaching,{0,0,-.05F},swing,upperEdge)==0,
              "Step lead is limited to approaching the new surface within the sole probe distance");
        std::array<Vector3,5> leaving;
        leaving.fill({0,.023F,-.021F});
        const auto lowerAfterEdge = [](const Vector3& point) -> std::optional<float> {
            const float y = point[2]<0 ? .16F : 0.F;
            return y>point[1] ? std::optional{y} : std::nullopt;
        };
        const auto transfer = swingLandingCorrection(leaving,{0,0,1},0,.08F,1.F/60.F,swing,lowerAfterEdge);
        check(std::abs(transfer.forward-.03F)<1e-6F && std::abs(transfer.lift-.08F)<1e-6F,
              "A landing foot clears the trailing edge without increasing the vertical limit");
        const auto rigid=loadEmbeddedGltfAsset(rigidFixture(),true);
        const auto weighted=sampleAnimationBlend(rigid,{{0,0,.25F,false,2},{0,2,.75F,false,2}});
        check(std::abs(weighted.local[0].translation[0]-3.5F)<1e-6F,"Weighted clips blend in local space");
        check(std::abs(weighted.local[1].scale[0]-.25F)<1e-6F,"Weighted scale reaches the resolved pose");
        for(int kind=0;kind<4;++kind){
            std::vector<azurerender::AnimationClipSample> samples{{0,0,1,false,2}};
            if(kind==0)samples[0].clip=9;
            if(kind==1)samples[0].weight=.5F;
            if(kind==2)samples[0].duration=3;
            if(kind==3)samples[0].weight=-1;
            bool rejected=false;try{(void)sampleAnimationBlend(rigid,samples);}catch(const std::exception&){rejected=true;}
            check(rejected,"Invalid weighted frame or bound duration rejects");
        }
        const auto rigidBind=bindAnimationPose(rigid);
        const auto moving=sampleAnimationPose(rigid,0,1,false);
        const auto moved=azurerender::deformedVertexPosition(rigid,0,&moving,{0,0});
        check(std::abs(moved[0]-3)<1e-6F && std::abs(moved[1]-3)<1e-6F,
            "Unskinned mesh must follow its animated parent on the deformation path");
        check(azurerender::deformedVertexPosition(rigid,3,&moving,{0,0})==std::array<float,3>{-5,0,0},
            "Independent static mesh must preserve its bind transform");
        const auto vanished=sampleAnimationPose(rigid,0,2,false);
        check(azurerender::deformedVertexPosition(rigid,0,&vanished,{0,0})==azurerender::deformedVertexPosition(rigid,1,&vanished,{0,0}),
            "STEP zero scale must collapse rigid geometry at the lifetime boundary");
        check(azurerender::deformedVertexPosition(rigid,0,&rigidBind,{0,0})==std::array<float,3>{2,3,0},
            "Rigid bind pose must preserve authored placement");
        const auto rigidBounds=azurerender::JointBounds::build(rigid).evaluate(rigid,{0,0},moving.jointMatrices,&moving);
        check(rigidBounds.maximum[0]>=4 && rigidBounds.minimum[0]<=-5,
            "Animated rigid geometry must contribute its current bounds");
        const auto mixed=loadEmbeddedGltfAsset(rigidFixture(true),true);
        const auto mixedPose=sampleAnimationPose(mixed,0,1,false);
        check(mixed.vertices[0].joints[0]==1 && mixed.vertices[3].joints[0]==0,
            "Rigid palette entries must preserve real skin joint indices");
        check(azurerender::deformedVertexPosition(mixed,0,&mixedPose,{0,0})==std::array<float,3>{3,3,0}
            && azurerender::deformedVertexPosition(mixed,3,&mixedPose,{0,0})==std::array<float,3>{3,0,0},
            "A mixed asset must animate rigid children and real skin through one palette");
        for(const int delta:{-1,1}) {
            const auto standard=loadEmbeddedGltfAsset(rigidFixture(true,delta),true);
            const auto preserved=loadEmbeddedGltfAsset(rigidFixture(true,delta,true),true);
            const auto& defaultWeights=standard.vertices.at(3).weights;
            const auto& sourceWeights=preserved.vertices.at(3).weights;
            check(std::abs(defaultWeights[0]+defaultWeights[1]-1.0F)<1e-7F,
                  "Ordinary glTF weights must remain normalized at import");
            check(sourceWeights==std::array<float,4>{32768.0F/65535.0F,
                      static_cast<float>(32767+delta)/65535.0F,0,0},
                  "Opted-in source weights must retain each original UNORM16 code");
            check(defaultWeights!=sourceWeights,"The fixture must exercise quantization at both boundaries");
        }
        for(const int delta:{0,-2,2}) {
            bool rejected=false;
            try { (void)loadEmbeddedGltfAsset(rigidFixture(true,delta,true),true); }
            catch(const std::runtime_error&) { rejected=true; }
            check(rejected,"Source weight codes require normalized UINT16 and a sum within one code");
        }
        LoadedAsset asset;
        asset.hasSkin = true;
        asset.nodes.resize(2);
        asset.nodes[1].parent = 0;
        asset.nodes[1].translation = {0, 1, 0};
        asset.jointNodes = {1};
        std::array<float, 16> identity{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
        asset.inverseBindMatrices = {identity};
        asset.nodeWorldMatrices = {identity, identity};
        AssetAnimation idle; idle.name = "idle"; idle.endTime = 1;
        idle.samplers.push_back({{0,1}, {{0,1,0,0},{2,1,0,0}}});
        idle.channels.push_back({0,1,AssetAnimationPath::Translation});
        AssetAnimation walk = idle; walk.name = "walk";
        walk.samplers[0].outputValues = {{4,1,0,0},{6,1,0,0}};
        asset.animations = {idle, walk};
        const auto original = asset.nodeWorldMatrices;
        const LoadedAsset& immutable = asset;
        auto first = sampleAnimationPose(immutable, 0, .25F);
        auto second = sampleAnimationPose(immutable, 1, .75F);
        check(std::abs(first.jointMatrices[0][12]-.5F)<1e-6F, "First instance must sample its own time");
        check(std::abs(second.jointMatrices[0][12]-5.5F)<1e-6F, "Second instance must sample another clip");
        check(asset.nodeWorldMatrices == original, "Shared skeleton must stay immutable");
        auto blended = blendAnimationPoses(immutable, first, second, .25F);
        check(std::abs(blended.jointMatrices[0][12]-1.75F)<1e-6F, "Blend must interpolate local poses");
        auto expressive=asset;expressive.defaultMorphWeights={{0,0},{0,0}};
        for(std::size_t i=0;i<expressive.animations.size();++i){
            auto& clip=expressive.animations[i];
            const float sign=i==0?1.F:-1.F;
            clip.samplers.push_back({{0,1},{{0,0,0,sign},{0,0,0,sign}}});
            clip.channels.push_back({1,1,AssetAnimationPath::Rotation});
            AssetAnimationSampler morph;
            morph.curve={{0,1},{0,0,1,static_cast<float>(i)},2};
            clip.samplers.push_back(morph);clip.channels.push_back({2,1,AssetAnimationPath::Weights});
        }
        const auto expressivePose=sampleAnimationBlend(expressive,{{0,1,.5F,false,1},{1,1,.5F,false,1}});
        check(std::abs(expressivePose.local[1].rotation[3]-1)<1e-6F,
            "Opposite quaternion signs must preserve orientation when blending");
        check(expressivePose.morphWeights[1]==MorphWeightState{1,.5F},
            "Weighted morph channels must reach the shared resolved pose");
        check(std::abs(expressivePose.jointMatrices[0][12]-4)<1e-6F,
            "Weighted translation must resolve through the skin palette");
        auto clamped = sampleAnimationPose(immutable, 0, 2, false);
        check(std::abs(clamped.jointMatrices[0][12]-2)<1e-6F, "Nonloop clips must hold their last key");
        auto worker = std::async(std::launch::async, [&] { return sampleAnimationPose(immutable, 1, .25F); });
        auto concurrent = sampleAnimationPose(immutable, 0, .75F);
        check(std::abs(worker.get().jointMatrices[0][12]-4.5F)<1e-6F && std::abs(concurrent.jointMatrices[0][12]-1.5F)<1e-6F, "Concurrent instances must stay independent");
        bool rejected = false;
        try { (void)sampleAnimationPose(immutable, 4, 0); } catch (const std::exception&) { rejected = true; }
        check(rejected, "Missing clip must be rejected");
        // Per-joint envelopes must contain a weighted, morphed vertex after
        // arbitrary affine poses, including negative morph weights.
        LoadedAsset bounded;
        bounded.hasSkin=true; bounded.jointMatrices={identity,identity};
        AssetVertex vertex{}; vertex.position={2,3,4}; vertex.morph0={1,-2,3};
        vertex.joints={0,1,0,0}; vertex.weights={.25F,.75F,0,0};
        bounded.vertices={vertex};
        auto matrices=bounded.jointMatrices;matrices[0][12]=8;matrices[1][13]=-4;
        const auto envelopes=azurerender::JointBounds::build(bounded);
        auto envelope=envelopes.evaluate(bounded,{-2,0},matrices);
        check(envelope.minimum[0]<=2 && envelope.maximum[0]>=2
            && envelope.minimum[1]<=4 && envelope.maximum[1]>=4
            && envelope.minimum[2]<=-2 && envelope.maximum[2]>=-2,
            "Joint envelope must contain weighted transformed morph position");
        azurerender::scene::SceneDescription description;
        description.resources={{"hero","C:/models/hero.glb"},{"box","C:/models/box.gltf"},
            {"alias","C:/models/./box.gltf"},{"hero-copy","C:/models/hero.glb"}};
        azurerender::scene::ResourceLayout layout(description);
        check(layout.paths.size()==2 && layout.meshKey("alias")==1 && layout.meshKey("hero-copy")==0,
            "Aliases must share a mesh while preserving resource identity");
        std::cout << "Immutable sampling, independent instances, local blend and nonloop endpoint passed\n";
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
