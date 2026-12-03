#include "animation/ExpressionPose.hpp"
#include "animation/MaskedAnimation.hpp"
#include "assets/AssetDeformation.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <fstream>
#include <functional>
#include <algorithm>
#include <numeric>
#include <limits>
void check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
double rotationError(std::array<float,4> actual, std::array<float,4> expected) {
    std::array<double,4> a{}, b{};
    std::copy(actual.begin(),actual.end(),a.begin());
    std::copy(expected.begin(),expected.end(),b.begin());
    const auto norm = [](const auto& q) { return std::sqrt(std::inner_product(q.begin(),q.end(),q.begin(),0.)); };
    const auto first=norm(a), second=norm(b);
    const auto sign=std::inner_product(a.begin(),a.end(),b.begin(),0.)<0 ? -1. : 1.;
    double difference=0., sum=0.;
    for (std::size_t index=0; index<a.size(); ++index) {
        const auto x=a[index]/first, y=sign*b[index]/second;
        difference+=(x-y)*(x-y);
        sum+=(x+y)*(x+y);
    }
    return 4.*std::atan2(std::sqrt(difference),std::sqrt(sum))*180./3.141592653589793;
}
void verifyHumanoidReference(const char* path) {
    using Json = nlohmann::json;
    std::ifstream stream(path);
    Json document;
    stream >> document;
    LoadedAsset asset;
    asset.nodes.resize(1);
    asset.nodes[0].name="fixture";
    auto base=bindAnimationPose(asset);
    const auto fingerprint=expressionSkeletonFingerprint(asset);
    double largest=0.;
    std::size_t count=0;
    for (const auto& group : document.at("joints")) {
        auto joint=group.at("basis");
        joint["path"]="fixture";
        for (const auto& sample : group.at("samples")) {
            joint["offset"]=sample.at("offset");
            base.local[0].rotation=sample.at("base");
            const auto preset=expressionPoseFromJson({{"schemaVersion",2},{"id","gaze-reference"},
                {"skeletonFingerprint",fingerprint},{"humanoidRotations",Json::array({joint})}});
            const auto out=applyExpressionPose(asset,base,preset,1.F);
            largest=std::max(largest,rotationError(out.local[0].rotation,sample.at("expected")));
            ++count;
        }
    }
    check(count >= 15000 && largest < .001, "Source humanoid rotation reference exceeds tolerance");
    std::cout<<"Humanoid rotation samples "<<count<<" maximum error degrees "<<largest<<'\n';
}

void verifyNamedBoneLayers(const LoadedAsset& asset, const AssetPose& base) {
    using Json = nlohmann::json;
    constexpr float quarterTurn = .70710678118F;
    const Json first = {{"id", "tilt"}, {"weight", .5},
        {"bones", Json::array({
            {{"path", "body/lid"}, {"translation", {2,0,0}}, {"rotation", {quarterTurn,0,0,quarterTurn}}},
            {{"path", "body/jaw"}, {"translation", {0,0,4}}},
        })}};
    const Json second = {{"id", "look"}, {"weight", .25},
        {"bones", Json::array({
            {{"path", "body/lid"}, {"translation", {0,2,0}}, {"rotation", {0,quarterTurn,0,quarterTurn}}},
        })}};
    const Json document = {{"schemaVersion", 3}, {"id", "observed-bone-layers"},
        {"skeletonFingerprint", expressionSkeletonFingerprint(asset)}, {"boneLayers", Json::array({first, second})}};

    const auto preset = expressionPoseFromJson(document);
    const auto roundTrip = expressionPoseToJson(preset).at("boneLayers");
    check(roundTrip[0]["id"] == "tilt" && roundTrip[1]["id"] == "look" && roundTrip[1]["weight"] == .25,
          "Serialization preserves bone-layer order and weight");
    const auto pose = applyExpressionPose(asset, base, preset);
    check(pose.local[0].translation[0] == 2 && pose.local[1].translation[0] == 1 &&
          pose.local[1].translation[1] == .5F && pose.local[2].translation[2] == 2,
          "Each weight affects the bones addressed by that layer");
    constexpr float sx = .38268343237F;
    constexpr float cx = .92387953251F;
    constexpr float sy = .19509032202F;
    constexpr float cy = .98078528040F;
    check(rotationError(pose.local[1].rotation, {sx*cy, cx*sy, sx*sy, cx*cy}) < .001,
          "Two overlapping rotation deltas compose in authored array order");

    Json disabled = document;
    disabled["boneLayers"][1]["weight"] = 0.F;
    const auto half = applyExpressionPose(asset, base, expressionPoseFromJson(disabled), .5F);
    check(half.local[1].translation[0] == .5F && half.local[1].translation[1] == 0 &&
          half.local[2].translation[2] == 1,
          "Zero layer weight disables only that layer and global weight scales the other");

    auto correction = std::make_shared<RuntimeBoneLayer>();
    correction->authored = std::make_shared<ExpressionPose>(preset);
    correction->bones.push_back({1, "lid", {0,0,0,1}});
    ExpressionPose corrected;
    corrected.runtimeBones = correction;
    const auto final = applyExpressionPose(asset, base, corrected);
    check(rotationError(final.local[1].rotation, {0,0,0,1}) < .001 &&
          final.local[1].translation[1] == .5F && final.local[2].translation[2] == 2,
          "Runtime bone correction preserves composed translations and other authored bones");

    const auto expectRejected = [&](const Json& invalid, const char* reason) {
        bool rejected = false;
        try { (void)expressionPoseFromJson(invalid); }
        catch (const std::invalid_argument&) { rejected = true; }
        check(rejected, reason);
    };
    Json invalid = document;
    invalid["boneLayers"][1]["id"] = "tilt";
    expectRejected(invalid, "Duplicate layer IDs must reject");
    invalid = document;
    invalid["boneLayers"][1]["weight"] = 2.F;
    expectRejected(invalid, "Layer weights outside the supported range must reject");
    invalid = document;
    invalid["boneLayers"][1]["bones"].push_back(second["bones"].front());
    expectRejected(invalid, "Duplicate bone paths within a layer must reject");
    invalid = document;
    invalid["schemaVersion"] = 2;
    expectRejected(invalid, "Named layers require expression schema version three");
    std::cout << "Named pose layers preserve independent masks, composition order and runtime correction\n";
}

namespace {
using Json = nlohmann::json;
using Direction = std::array<float, 3>;

Json gazePreset(const LoadedAsset& asset, Direction target, Json eyes) {
    return {{"schemaVersion", 4}, {"id", "eye-gaze-fixture"},
            {"skeletonFingerprint", expressionSkeletonFingerprint(asset)},
            {"gaze", {{"targetModel", target}, {"eyes", std::move(eyes)}}}};
}

Json eye(const char* path, Direction forward, float limit = 180) {
    return {{"path", path}, {"localForward", forward}, {"maxAngleDegrees", limit}};
}

double aimError(const AssetPose& pose, std::size_t index, Direction localForward, Direction target) {
    const auto& matrix = pose.nodeWorldMatrices.at(index);
    std::array<double, 3> forward{}, aim{}, cross{};
    for (std::size_t axis = 0; axis < 3; ++axis) {
        forward[axis] = double(matrix[axis]) * localForward[0] + double(matrix[axis + 4]) * localForward[1]
            + double(matrix[axis + 8]) * localForward[2];
        aim[axis] = double(target[axis]) - matrix[axis + 12];
    }
    for (std::size_t axis = 0; axis < 3; ++axis) {
        const auto u = (axis + 1) % 3, v = (axis + 2) % 3;
        cross[axis] = forward[u] * aim[v] - forward[v] * aim[u];
    }
    return std::atan2(std::hypot(cross[0], cross[1], cross[2]),
                      std::inner_product(forward.begin(), forward.end(), aim.begin(), 0.))
        * 180 / 3.141592653589793;
}

void verifyEyeGaze() {
    constexpr float quarterTurn = .70710678118F;
    LoadedAsset asset;
    asset.nodes.resize(5);
    asset.nodes[0].name = "rig";
    asset.nodes[1].name = "left-socket";
    asset.nodes[1].parent = 0;
    asset.nodes[1].translation = {-.4F, .2F, .1F};
    asset.nodes[1].rotation = {0, quarterTurn, 0, quarterTurn};
    asset.nodes[1].scale = {1.25F, .8F, 1.1F};
    asset.nodes[2].name = "left-eye";
    asset.nodes[2].parent = 1;
    asset.nodes[2].translation = {0, 0, .12F};
    asset.nodes[3].name = "right-socket";
    asset.nodes[3].parent = 0;
    asset.nodes[3].translation = {.4F, .2F, .1F};
    asset.nodes[3].rotation = {0, 0, -quarterTurn, quarterTurn};
    asset.nodes[4].name = "right-eye";
    asset.nodes[4].parent = 3;
    asset.nodes[4].translation = {.15F, 0, 0};
    const Direction target{3, 1, 4}, left{0, 0, 2}, right{1, 0, 0};
    const auto document = gazePreset(asset, target, Json::array({
        eye("rig/left-socket/left-eye", left), eye("rig/right-socket/right-eye", right)
    }));
    const auto preset = expressionPoseFromJson(document);
    const auto encoded = expressionPoseToJson(preset);
    check(encoded["gaze"] == document["gaze"], "Version four round trips both eye axes and the target");
    auto base = bindAnimationPose(asset);
    base.local[0].rotation = {0, 0, .382683432F, .923879533F};
    resolveAssetPose(asset, base);
    const auto pose = applyExpressionPose(asset, base, expressionPoseFromJson(encoded));
    const auto leftError = aimError(pose, 2, left, target);
    const auto rightError = aimError(pose, 4, right, target);
    check(std::max(leftError, rightError) < .01, "Different eye axes must converge after parent animation");
    check(pose.local[0].rotation == base.local[0].rotation && pose.local[3].rotation == base.local[3].rotation,
          "Eye gaze preserves the sampled parent rotations");

    auto limited = document;
    limited["gaze"]["eyes"][0]["maxAngleDegrees"] = 12;
    limited["gaze"]["eyes"][1]["maxAngleDegrees"] = 0;
    const auto half = applyExpressionPose(asset, base, expressionPoseFromJson(limited), .5F);
    const auto limitedAngle = rotationError(half.local[2].rotation, base.local[2].rotation);
    check(std::abs(limitedAngle - 6) < .001 &&
          half.local[4].rotation == base.local[4].rotation, "The angular cap applies in eye parent space before weighting");
    const auto zero = applyExpressionPose(asset, base, preset, 0);
    check(zero.local[2].rotation == base.local[2].rotation && zero.local[4].rotation == base.local[4].rotation,
          "A zero expression weight keeps both eye rotations");

    auto coincident = document;
    const auto& origin = base.nodeWorldMatrices.at(2);
    coincident["gaze"]["targetModel"] = {origin[12], origin[13], origin[14]};
    const auto coincidentPose = applyExpressionPose(asset, base, expressionPoseFromJson(coincident));
    check(coincidentPose.local[2].rotation == base.local[2].rotation &&
          aimError(coincidentPose, 4, right, {origin[12], origin[13], origin[14]}) < .01,
          "A coincident target preserves only the degenerate eye");

    const auto rejected = [](const auto& action, const char* message) {
        bool invalid = false;
        try { action(); } catch (const std::invalid_argument&) { invalid = true; }
        check(invalid, message);
    };
    auto malformed = document;
    for (const auto version : {3, 5}) {
        malformed["schemaVersion"] = version;
        rejected([&] { (void)expressionPoseFromJson(malformed); }, "Version mismatches explicitly reject gaze");
    }
    malformed = document;
    malformed["schemaVersion"] = 4.5;
    rejected([&] { (void)expressionPoseFromJson(malformed); }, "Fractional schema versions reject");
    malformed = document;
    malformed["gaze"]["eyes"][0]["localForward"] = {0, 0, 0};
    rejected([&] { (void)expressionPoseFromJson(malformed); }, "A zero eye axis rejects");
    malformed = document;
    malformed["gaze"]["eyes"][0]["maxAngleDegrees"] = 181;
    rejected([&] { (void)expressionPoseFromJson(malformed); }, "An excessive angle rejects");
    malformed = document;
    malformed["gaze"]["targetModel"][0] = std::numeric_limits<float>::infinity();
    rejected([&] { (void)expressionPoseFromJson(malformed); }, "A nonfinite target rejects");
    malformed = document;
    malformed["gaze"]["eyes"][0]["path"] = "rig/absent-eye";
    const auto badPath = expressionPoseFromJson(malformed);
    rejected([&] { (void)applyExpressionPose(asset, base, badPath, 0); }, "A missing eye path rejects before sampling");
    malformed = document;
    malformed["gaze"]["eyes"][0]["path"] = "rig/right-socket";
    const auto nested = expressionPoseFromJson(malformed);
    rejected([&] { (void)applyExpressionPose(asset, base, nested); }, "Nested eye bindings reject");

    LoadedAsset single;
    single.nodes.resize(1);
    single.nodes[0].name = "eye";
    const auto opposite = gazePreset(single, {0, 0, -2}, Json::array({eye("eye", {0, 0, 1})}));
    const auto flipped = applyExpressionPose(single, bindAnimationPose(single), expressionPoseFromJson(opposite));
    check(aimError(flipped, 0, {0, 0, 1}, {0, 0, -2}) < .01, "Opposite directions are resolved deterministically");
    std::cout << "Asymmetric eye axes maximum aim error degrees " << std::max(leftError, rightError) << '\n';
    std::cout << "Half-weight limited correction degrees " << limitedAngle << '\n';
}

void verifyOperatorEyeGaze(const char* modelPath) {
    const auto asset = loadGltfAsset(modelPath);
    const auto paths = azurerender::animationSkeletonPaths(asset);
    constexpr const char* left = "mount/hinge/tip/left-eye";
    constexpr const char* right = "mount/hinge/tip/right-eye";
    const Direction target{.4F, .35F, 3}, forward{0, 0, 1};
    const auto preset = expressionPoseFromJson(gazePreset(asset, target, Json::array({
        eye(left, forward), eye(right, forward)
    })));
    double largest = 0;
    for (const auto time : {0.F, .2F, .4F}) {
        const auto base = sampleAnimationPose(asset, 1, time, false);
        const auto aimed = applyExpressionPose(asset, base, preset);
        for (const auto* path : {left, right}) {
            const auto found = std::find(paths.begin(), paths.end(), path);
            check(found != paths.end(), "Original operator has both authored eye nodes");
            largest = std::max(largest, aimError(aimed, static_cast<std::size_t>(found - paths.begin()), forward, target));
        }
    }
    check(largest < .01, "Original operator eyes align with the model target through animated head poses");
    std::cout << "Original operator maximum aim error degrees " << largest << '\n';
}
}

int main(int argc,char** argv){try{
    if (argc == 3 && std::string(argv[1]) == "--gaze-operator") {
        verifyOperatorEyeGaze(argv[2]);
        return 0;
    }
    if (argc==3 && std::string(argv[1])=="--audit-humanoid") {
        verifyHumanoidReference(argv[2]);
        return 0;
    }
    if((argc==5||argc==6)&&std::string(argv[1])=="--evaluate"){
        const auto asset=loadGltfAsset(argv[2]);std::ifstream input(argv[3]);nlohmann::json json;input>>json;
        const float time=argc==6?std::stof(argv[5]):0;
        const auto preset=expressionPoseFromJson(json);const auto pose=applyExpressionPose(asset,sampleAnimationPose(asset,0,time,false),preset,1);
        auto positions=nlohmann::json::array();for(std::size_t i=0;i<asset.vertices.size();++i)positions.push_back(azurerender::deformedVertexPosition(asset,i,&pose,{0,0}));
        auto origins=nlohmann::json::object();for(std::size_t i=0;i<asset.nodes.size();++i){const auto& m=pose.nodeWorldMatrices[i];origins[asset.nodes[i].name]={m[12],m[13],m[14]};}
        std::ofstream out(argv[4]);out<<nlohmann::json{{"positions",positions},{"boneOrigins",origins},{"sourceKind","authored"},{"preset",preset.id}}.dump();if(!out)throw std::runtime_error("Cannot write evaluated expression");return 0;
    }
    if(argc==4&&std::string(argv[1])=="--inspect"){
        const auto asset=loadGltfAsset(argv[2]);nlohmann::json report={{"skeletonFingerprint",expressionSkeletonFingerprint(asset)},{"nodes",nlohmann::json::array()},{"vertexCount",asset.vertices.size()}};
        std::function<std::string(std::size_t)> path=[&](std::size_t i){const auto& n=asset.nodes.at(i);return (n.parent>=0?path(n.parent)+"/":"")+(n.name.empty()?"@node:"+std::to_string(i):n.name);};
        for(std::size_t i=0;i<asset.nodes.size();++i){const auto& node=asset.nodes[i];report["nodes"].push_back({{"index",i},{"path",path(i)},{"name",node.name},{"translation",node.translation},{"rotation",node.rotation},{"scale",node.scale}});}
        report["preparedPositions"]=nlohmann::json::array();for(const auto& vertex:asset.vertices)report["preparedPositions"].push_back(vertex.position);
        std::ofstream out(argv[3]);out<<report.dump(2);if(!out)throw std::runtime_error("Cannot write asset inspection");return 0;
    }
    LoadedAsset asset;asset.nodes.resize(3);asset.nodes[0].name="body";
    asset.nodes[1].name="lid";asset.nodes[1].parent=0;asset.nodes[2].name="jaw";asset.nodes[2].parent=0;
    asset.defaultMorphWeights={{0,0,0},{},{}};
    MorphTargetRange range;range.node=0;range.targets.resize(3);range.targets[2].name="opening";asset.morphRanges={range};
    auto base=bindAnimationPose(asset);base.local[0].translation[0]=2;
    verifyNamedBoneLayers(asset, base);
    ExpressionPose blink;blink.id="fixture-blink";blink.skeletonFingerprint=expressionSkeletonFingerprint(asset);
    blink.bones.push_back({"body/lid",{0,-.1F,0},{0,0,0,1}});
    auto result=applyExpressionPose(asset,base,blink,1);
    check(result.local[0].translation[0]==2,"Body animation must survive face layer");
    check(result.local[1].translation[1]==-.1F,"Closed lid delta must apply");
    check(base.local[1].translation[1]==0,"Shared base pose remains immutable");
    ExpressionPose jaw=blink;jaw.bones={{"body/jaw",{0,-.2F,0},{0,0,0,1}}};
    jaw.morphs.push_back({"body","opening",.8F});
    auto mixed=applyExpressionPose(asset,result,jaw,.5F);
    check(mixed.local[1].translation[1]==-.1F&&mixed.local[2].translation[1]==-.1F,"Expression layers compose");
    check(std::abs(mixed.morphWeights[0][2]-.4F)<1e-6,"Third mechanical target must apply");
    const auto encoded=expressionPoseToJson(jaw);auto decoded=expressionPoseFromJson(encoded);
    check(decoded.morphs[0].targetId=="opening","Expression serialization retains stable target identity");
    bool rejected=false;try{jaw.skeletonFingerprint="wrong";(void)applyExpressionPose(asset,base,jaw,1);}catch(const std::exception&){rejected=true;}
    check(rejected,"Different skeleton must be rejected");
    rejected=false;try{blink.bones[0].path="missing";(void)applyExpressionPose(asset,base,blink,1);}catch(const std::exception&){rejected=true;}
    check(rejected,"Missing path must be rejected");
    auto additive=decoded;
    additive.schemaVersion=2;
    additive.id="additive-shape-fixture";
    additive.morphs[0].weight=.2F;
    additive.morphs[0].additive=true;
    const auto stored=expressionPoseFromJson(expressionPoseToJson(additive));
    const auto withMouth=applyExpressionPose(asset,mixed,stored,.5F);
    check(std::abs(withMouth.morphWeights[0][2]-.5F)<1e-6F,"Additive shape preserves the animated base weight");
    const auto withClosedMouth=applyExpressionPose(asset,mixed,stored,0.F);
    check(withClosedMouth.morphWeights[0][2]==mixed.morphWeights[0][2],"Zero blend preserves weight");
    std::cout<<"Expression body coexistence, layers, mechanical target and rejection passed\n";
    verifyEyeGaze();
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
