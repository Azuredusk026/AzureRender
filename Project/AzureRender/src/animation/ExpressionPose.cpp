#include "animation/ExpressionPose.hpp"
#include "animation/LayerPathCache.hpp"
#include "animation/QuaternionMath.hpp"
#include "scene/TransformEditing.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>
#include <numeric>
#include <stdexcept>
std::vector<std::string> azurerender::animationLayerPaths(const LoadedAsset& asset){
    std::vector<std::string> result(asset.nodes.size());std::vector<int> state(asset.nodes.size());
    std::function<void(std::size_t)> visit=[&](std::size_t i){
        if(state.at(i)==2)return;if(state[i]==1)throw std::invalid_argument("Cyclic expression skeleton");state[i]=1;
        const auto& node=asset.nodes.at(i);const auto name=node.name.empty()?"@node:"+std::to_string(i):node.name;
        if(node.parent>=0){visit(static_cast<std::size_t>(node.parent));result[i]=result.at(node.parent)+"/";}
        result[i]+=name;state[i]=2;
    };for(std::size_t i=0;i<result.size();++i)visit(i);return result;
}
std::vector<std::string> azurerender::animationSkeletonPaths(const LoadedAsset& asset) {
    auto paths = animationLayerPaths(asset);
    if (std::set<std::string>(paths.begin(), paths.end()).size() != paths.size())
        throw std::invalid_argument("Ambiguous expression node path");
    return paths;
}
namespace {
template<std::size_t N> void finite(const std::array<float,N>& value){for(float v:value)if(!std::isfinite(v))throw std::invalid_argument("Nonfinite expression value");}
constexpr std::size_t kExpressionTargetBudget = 4096;
constexpr std::size_t kEyeBindingBudget = 2;

void validateBoneDeltas(const std::vector<ExpressionBoneDelta>& bones) {
    std::set<std::string> paths;
    for (const auto& bone : bones) {
        finite(bone.translation);
        finite(bone.rotation);
        const auto norm = std::inner_product(bone.rotation.begin(), bone.rotation.end(), bone.rotation.begin(), 0.F);
        if (bone.path.empty() || !paths.insert(bone.path).second || norm < 1e-12F)
            throw std::invalid_argument("Invalid expression bone delta");
    }
}

void validate(const ExpressionPose& value){
    if (value.schemaVersion < 1 || value.schemaVersion > 4 || value.id.empty() || value.skeletonFingerprint.empty())
        throw std::invalid_argument("Invalid expression identity or version");
    if (value.bones.size() > kExpressionTargetBudget || value.morphs.size() > kExpressionTargetBudget ||
        value.humanoidRotations.size() > kExpressionTargetBudget)
        throw std::invalid_argument("Expression target budget exceeded");
    if (value.schemaVersion < 3 && !value.boneLayers.empty())
        throw std::invalid_argument("Named bone layers require expression schema version three or later");
    if (value.gaze) {
        if (value.schemaVersion != 4 || value.gaze->eyes.empty() || value.gaze->eyes.size() > kEyeBindingBudget)
            throw std::invalid_argument("Expression gaze requires one or two eyes in schema version four");
        finite(value.gaze->targetModel);
        std::set<std::string> paths;
        for (const auto& eye : value.gaze->eyes) {
            finite(eye.localForward);
            if (eye.path.empty() || !paths.insert(eye.path).second ||
                eye.localForward == std::array<float, 3>{} ||
                !std::isfinite(eye.maxAngleDegrees) || eye.maxAngleDegrees < 0 || eye.maxAngleDegrees > 180)
                throw std::invalid_argument("Invalid expression gaze eye binding");
        }
    }
    validateBoneDeltas(value.bones);
    std::set<std::string> layerIds;
    auto boneCount = value.bones.size();
    for (const auto& layer : value.boneLayers) {
        if (layer.id.empty() || !layerIds.insert(layer.id).second || layer.bones.empty() ||
            !std::isfinite(layer.weight) || layer.weight < 0.F || layer.weight > 1.F)
            throw std::invalid_argument("Invalid named expression bone layer");
        if (layer.bones.size() > kExpressionTargetBudget - boneCount)
            throw std::invalid_argument("Expression target budget exceeded");
        boneCount += layer.bones.size();
        validateBoneDeltas(layer.bones);
    }
    if (value.schemaVersion == 1 && (!value.humanoidRotations.empty() ||
            std::any_of(value.morphs.begin(), value.morphs.end(), [](const auto& morph) { return morph.additive; })))
        throw std::invalid_argument("Additive expression fields require version two");
    std::set<std::string> morphs;
    for(const auto& m:value.morphs)if(m.nodePath.empty()||m.targetId.empty()||!std::isfinite(m.weight)||!morphs.insert(m.nodePath+"\n"+m.targetId).second)throw std::invalid_argument("Invalid expression morph target");
    std::set<std::string> humanoid;
    for (const auto& joint : value.humanoidRotations) {
        finite(joint.zero);
        finite(joint.offset);
        const auto norm = std::inner_product(joint.zero.begin(), joint.zero.end(), joint.zero.begin(), 0.F);
        if (joint.path.empty() || !humanoid.insert(joint.path).second || std::abs(norm - 1.F) > .001F)
            throw std::invalid_argument("Invalid humanoid rotation binding");
        for (std::size_t axis = 0; axis < joint.axes.size(); ++axis) {
            finite(joint.axes[axis]);
            finite(joint.rates[axis]);
            for (std::size_t other = 0; other <= axis; ++other) {
                const auto dot = std::inner_product(joint.axes[axis].begin(), joint.axes[axis].end(), joint.axes[other].begin(), 0.F);
                if (std::abs(dot - (other == axis ? 1.F : 0.F)) > .001F)
                    throw std::invalid_argument("Humanoid rotation axes must be orthonormal");
            }
            if (joint.rates[axis][0] <= 0.F || joint.rates[axis][1] <= 0.F)
                throw std::invalid_argument("Humanoid rotation rates must be positive");
        }
    }
}
using Rotation = std::array<float,4>;

Rotation normalized(Rotation q) {
    const auto length = std::sqrt(std::inner_product(q.begin(), q.end(), q.begin(), 0.F));
    if (length <= 1e-7F || !std::isfinite(length))
        throw std::invalid_argument("Singular humanoid rotation");
    for (auto& value : q) value /= length;
    return q;
}

float project(const Rotation& q, const std::array<float,3>& axis) {
    return std::inner_product(axis.begin(), axis.end(), q.begin(), 0.F);
}

Rotation applyHumanoidOffset(const Rotation& current, const ExpressionHumanoidRotation& joint, float weight) {
    const auto relative = azurerender::quaternionProduct(azurerender::quaternionConjugate(joint.zero), current);
    const auto& twistAxis = joint.axes[2];
    const auto axial = project(relative, twistAxis);
    auto twist = normalized({axial*twistAxis[0], axial*twistAxis[1], axial*twistAxis[2], relative[3]});
    const auto swing = azurerender::quaternionProduct(relative, azurerender::quaternionConjugate(twist));
    if (twist[3] < 0.F)
        for (auto& value : twist) value = -value;

    std::array<float,3> angles{
        2.F*std::atan2(project(swing, joint.axes[0]), swing[3]),
        2.F*std::atan2(project(swing, joint.axes[1]), swing[3]),
        2.F*std::atan2(project(twist, twistAxis), twist[3])
    };
    for (std::size_t axis = 0; axis < angles.size(); ++axis) {
        const auto& rates = joint.rates[axis];
        const auto muscle = angles[axis] / rates[angles[axis] >= 0.F ? 1 : 0] + joint.offset[axis] * weight;
        angles[axis] = muscle * rates[muscle >= 0.F ? 1 : 0];
        if (!std::isfinite(angles[axis]) || std::abs(angles[axis]) >= 3.14159265F)
            throw std::invalid_argument("Humanoid rotation exceeds the local angular range");
    }

    // The swing stores the sum of the two orthogonal half-angle tangents.
    const auto first = std::tan(.5F * angles[0]);
    const auto second = std::tan(.5F * angles[1]);
    const auto rotatedSwing = normalized({first*joint.axes[0][0] + second*joint.axes[1][0],
        first*joint.axes[0][1] + second*joint.axes[1][1], first*joint.axes[0][2] + second*joint.axes[1][2], 1.F});
    const auto halfTwist = .5F * angles[2];
    const auto sine = std::sin(halfTwist);
    const Rotation rotatedTwist{sine*twistAxis[0], sine*twistAxis[1], sine*twistAxis[2], std::cos(halfTwist)};
    return normalized(azurerender::quaternionProduct(joint.zero, azurerender::quaternionProduct(rotatedSwing, rotatedTwist)));
}

using azurerender::internal::Vector3;

std::optional<Vector3> direction(double x, double y, double z, double minimum = 0) {
    const auto length = std::hypot(x, y, z);
    if (!std::isfinite(length) || length <= minimum) return std::nullopt;
    return Vector3{static_cast<float>(x / length), static_cast<float>(y / length), static_cast<float>(z / length)};
}

std::optional<Rotation> gazeRotation(const LoadedAsset& asset, const AssetPose& pose, std::size_t index,
                                    const ExpressionEyeGaze::Eye& eye, const Vector3& target, float weight) {
    using namespace azurerender::internal;
    const auto& origin = pose.nodeWorldMatrices[index];
    auto aim = direction(double(target[0]) - origin[12], double(target[1]) - origin[13],
                         double(target[2]) - origin[14], 1e-6);
    if (!aim) return std::nullopt;
    const auto parent = asset.nodes[index].parent;
    if (parent >= 0) {
        Matrix4 inverse;
        try {
            inverse = azurerender::scene::inverseAffine(pose.nodeWorldMatrices[parent]);
        } catch (const std::invalid_argument&) {
            return std::nullopt;
        }
        const auto component = [&](unsigned axis) {
            return double(inverse[axis]) * (*aim)[0] + double(inverse[axis + 4]) * (*aim)[1]
                + double(inverse[axis + 8]) * (*aim)[2];
        };
        aim = direction(component(0), component(1), component(2));
        if (!aim) return std::nullopt;
    }
    const auto& local = pose.local[index];
    const auto forward = direction(double(eye.localForward[0]) * local.scale[0],
                                   double(eye.localForward[1]) * local.scale[1],
                                   double(eye.localForward[2]) * local.scale[2]);
    if (!forward) return std::nullopt;
    const auto current = normalized(local.rotation);
    const Rotation pure{(*forward)[0], (*forward)[1], (*forward)[2], 0};
    using azurerender::quaternionProduct;
    const auto rotated = quaternionProduct(quaternionProduct(current, pure),
                                           azurerender::quaternionConjugate(current));
    const Vector3 from{rotated[0], rotated[1], rotated[2]};
    auto axis = cross(from, *aim);
    const auto sine = vectorLength(axis);
    const auto cosine = std::clamp(dot(from, *aim), -1.F, 1.F);
    if (sine <= 1e-7F) {
        if (cosine >= 0) return std::nullopt;
        // An opposite direction admits many axes. Select one deterministically.
        const auto weakest = std::min_element(from.begin(), from.end(),
            [](float a, float b) { return std::abs(a) < std::abs(b); });
        Vector3 basis{};
        basis[weakest - from.begin()] = 1;
        axis = cross(from, basis);
    }
    constexpr float radiansPerDegree = 3.14159265358979323846F / 180.F;
    const auto half = .5F * weight * std::min(std::atan2(sine, cosine), eye.maxAngleDegrees * radiansPerDegree);
    axis = scaleVector(normalize(axis), std::sin(half));
    return normalized(quaternionProduct({axis[0], axis[1], axis[2], std::cos(half)}, current));
}

}
std::string expressionSkeletonFingerprint(const LoadedAsset& asset){
    const auto names=azurerender::animationSkeletonPaths(asset);nlohmann::json records=nlohmann::json::array();
    for(std::size_t i=0;i<asset.nodes.size();++i){const auto& n=asset.nodes[i];records.push_back({names[i],n.translation,n.rotation,n.scale,n.usesMatrix,n.localMatrix});}
    const std::string serialized=nlohmann::json({records,asset.jointNodes,asset.inverseBindMatrices}).dump();
    std::uint64_t hash=14695981039346656037ULL;for(unsigned char c:serialized){hash^=c;hash*=1099511628211ULL;}
    std::ostringstream out;out<<"expression-v1-fnv64:"<<std::hex<<std::setw(16)<<std::setfill('0')<<hash;return out.str();
}
ExpressionPose expressionPoseFromJson(const nlohmann::json& json){
    const auto& version = json.at("schemaVersion");
    if (version != 1 && version != 2 && version != 3 && version != 4)
        throw std::invalid_argument("Unsupported expression schema version");
    ExpressionPose result;result.schemaVersion=version.get<std::uint32_t>();result.id=json.at("id");result.skeletonFingerprint=json.at("skeletonFingerprint");
    const auto readBone = [](const nlohmann::json& bone) -> ExpressionBoneDelta {
        return {bone.at("path"), bone.value("translation", std::array<float,3>{}),
                bone.value("rotation", std::array<float,4>{0,0,0,1})};
    };
    for (const auto& bone : json.value("bones", nlohmann::json::array()))
        result.bones.push_back(readBone(bone));
    if (const auto found = json.find("boneLayers"); found != json.end()) {
        if (result.schemaVersion < 3 || !found->is_array())
            throw std::invalid_argument("Expected a bone layer array in expression schema version three or later");
        for (const auto& layer : *found) {
            ExpressionBoneLayer named{layer.at("id"), layer.value("weight", 1.F), {}};
            const auto& bones = layer.at("bones");
            if (!bones.is_array()) throw std::invalid_argument("Expected a bone array in the named layer");
            for (const auto& bone : bones) named.bones.push_back(readBone(bone));
            result.boneLayers.push_back(std::move(named));
        }
    }
    for (const auto& m : json.value("morphs", nlohmann::json::array()))
        result.morphs.push_back({m.at("nodePath"), m.at("targetId"), m.at("weight"), m.value("additive", false)});
    for (const auto& joint : json.value("humanoidRotations", nlohmann::json::array()))
        result.humanoidRotations.push_back({joint.at("path"), joint.at("zero"), joint.at("axes"), joint.at("rates"), joint.at("offset")});
    if (const auto found = json.find("gaze"); found != json.end()) {
        if (result.schemaVersion != 4 || !found->is_object())
            throw std::invalid_argument("Expression gaze requires schema version four");
        const auto& eyes = found->at("eyes");
        if (!eyes.is_array() || eyes.empty() || eyes.size() > kEyeBindingBudget)
            throw std::invalid_argument("Expression gaze requires one or two eye bindings");
        ExpressionEyeGaze gaze{found->at("targetModel"), {}};
        for (const auto& eye : eyes)
            gaze.eyes.push_back({eye.at("path"), eye.at("localForward"), eye.at("maxAngleDegrees")});
        result.gaze = std::move(gaze);
    }
    validate(result);return result;
}
nlohmann::json expressionPoseToJson(const ExpressionPose& value){
    validate(value);
    const auto encodeBones = [](const std::vector<ExpressionBoneDelta>& bones) {
        auto result = nlohmann::json::array();
        for (const auto& bone : bones)
            result.push_back({{"path", bone.path}, {"translation", bone.translation}, {"rotation", bone.rotation}});
        return result;
    };
    nlohmann::json result{{"schemaVersion", value.schemaVersion}, {"id", value.id},
        {"skeletonFingerprint", value.skeletonFingerprint}, {"bones", encodeBones(value.bones)},
        {"morphs", nlohmann::json::array()}};
    if (value.schemaVersion >= 3) {
        auto& layers = result["boneLayers"] = nlohmann::json::array();
        for (const auto& layer : value.boneLayers)
            layers.push_back({{"id", layer.id}, {"weight", layer.weight}, {"bones", encodeBones(layer.bones)}});
    }
    for (const auto& m : value.morphs) {
        nlohmann::json record{{"nodePath", m.nodePath}, {"targetId", m.targetId}, {"weight", m.weight}};
        if (m.additive) record["additive"] = true;
        result["morphs"].push_back(std::move(record));
    }
    if (!value.humanoidRotations.empty()) {
        result["humanoidRotations"] = nlohmann::json::array();
        for (const auto& joint : value.humanoidRotations)
            result["humanoidRotations"].push_back({{"path", joint.path}, {"zero", joint.zero}, {"axes", joint.axes},
                                                  {"rates", joint.rates}, {"offset", joint.offset}});
    }
    if (value.gaze) {
        auto eyes = nlohmann::json::array();
        for (const auto& eye : value.gaze->eyes)
            eyes.push_back({{"path", eye.path}, {"localForward", eye.localForward}, {"maxAngleDegrees", eye.maxAngleDegrees}});
        result["gaze"] = {{"targetModel", value.gaze->targetModel}, {"eyes", std::move(eyes)}};
    }
    return result;
}
std::vector<float> morphOverridesFromJson(const std::string& text){
    if(text.empty())return {};const auto json=nlohmann::json::parse(text);if(json.at("schemaVersion")!=1)throw std::invalid_argument("Unknown morph override version");
    auto values=json.at("weights").get<std::vector<float>>();if(values.size()>kMorphTargetBudget)throw std::invalid_argument("Morph override budget exceeded");
    for(float v:values)if(!std::isfinite(v))throw std::invalid_argument("Nonfinite morph override");return values;
}
AssetPose applyExpressionPose(const LoadedAsset& asset,const AssetPose& base,const ExpressionPose& preset,float weight){
    if (const auto& layer = preset.runtimeBones) {
        auto result = layer->authored ? applyExpressionPose(asset, base, *layer->authored, layer->authoredWeight) : base;
        for (const auto& bone : layer->bones) {
            if (bone.index >= result.local.size() || bone.index >= asset.nodes.size() ||
                asset.nodes[bone.index].name != bone.name || asset.nodes[bone.index].usesMatrix) {
                throw std::invalid_argument("Runtime bone layer does not match the rendered skeleton");
            }
            result.local[bone.index].rotation = bone.rotation;
            if (bone.translation) {
                finite(*bone.translation);
                result.local[bone.index].translation = *bone.translation;
            }
        }
        resolveAssetPose(asset, result);
        return result;
    }
    validate(preset);if(!std::isfinite(weight)||weight<0||weight>1)throw std::invalid_argument("Expression blend must be in [0,1]");
    if(preset.skeletonFingerprint!=expressionSkeletonFingerprint(asset))throw std::invalid_argument("Expression skeleton fingerprint mismatch");
    if(base.local.size()!=asset.nodes.size())throw std::invalid_argument("Expression base pose size mismatch");
    auto result=base;const auto names=azurerender::animationSkeletonPaths(asset);std::map<std::string,std::size_t> lookup;for(std::size_t i=0;i<names.size();++i)lookup[names[i]]=i;
    for (const auto& joint : preset.humanoidRotations) {
        const auto found = lookup.find(joint.path);
        if (found == lookup.end()) throw std::invalid_argument("Missing humanoid rotation path: " + joint.path);
        const auto index = found->second;
        if (asset.nodes[index].usesMatrix) throw std::invalid_argument("Humanoid rotation requires a decomposed TRS target");
        if (weight > 0.F) result.local[index].rotation = applyHumanoidOffset(result.local[index].rotation, joint, weight);
    }
    const auto applyBones = [&](const std::vector<ExpressionBoneDelta>& bones, float blend) {
        for (const auto& bone : bones) {
            const auto found = lookup.find(bone.path);
            if (found == lookup.end()) throw std::invalid_argument("Missing expression bone: " + bone.path);
            const auto index = found->second;
            if (asset.nodes[index].usesMatrix)
                throw std::invalid_argument("Expression requires decomposed TRS target");
            auto& local = result.local[index];
            for (std::size_t axis = 0; axis < 3; ++axis)
                local.translation[axis] += bone.translation[axis] * blend;
            auto delta = bone.rotation;
            const auto norm = std::sqrt(std::inner_product(delta.begin(), delta.end(), delta.begin(), 0.F));
            for (auto& value : delta) value /= norm;
            if (delta[3] < 0.F) for (auto& value : delta) value = -value;
            const float angle = std::acos(std::clamp(delta[3], -1.F, 1.F));
            const float sine = std::sin(angle);
            if (sine > 1e-6F) {
                for (std::size_t axis = 0; axis < 3; ++axis)
                    delta[axis] *= std::sin(angle * blend) / sine;
                delta[3] = std::cos(angle * blend);
            } else {
                delta = {0,0,0,1};
            }
            local.rotation = azurerender::quaternionProduct(local.rotation, delta);
        }
    };
    applyBones(preset.bones, weight);
    for (const auto& layer : preset.boneLayers)
        applyBones(layer.bones, weight * layer.weight);
    if(result.morphWeights.size()!=asset.nodes.size())result.morphWeights=asset.defaultMorphWeights;
    result.morphWeights.resize(asset.nodes.size());
    for(const auto& m:preset.morphs){const auto found=lookup.find(m.nodePath);if(found==lookup.end())throw std::invalid_argument("Missing expression morph node");bool matched=false;
        for(const auto& range:asset.morphRanges)if(range.node==found->second){
            for(std::size_t i=0;i<range.targets.size();++i)if(range.targets[i].name==m.targetId){
                if(matched)continue;auto& weights=result.morphWeights[found->second];weights.resize(range.targets.size(),0);weights[i]+=(m.additive ? m.weight : m.weight-weights[i])*weight;matched=true;
            }
        }if(!matched)throw std::invalid_argument("Missing expression morph target: "+m.targetId);
    }
    resolveAssetPose(asset, result);
    if (preset.gaze) {
        std::array<std::size_t, kEyeBindingBudget> indices{};
        const auto& eyes = preset.gaze->eyes;
        for (std::size_t i = 0; i < eyes.size(); ++i) {
            const auto found = lookup.find(eyes[i].path);
            if (found == lookup.end() || asset.nodes[found->second].usesMatrix)
                throw std::invalid_argument("Gaze requires a decomposed eye bone: " + eyes[i].path);
            indices[i] = found->second;
        }
        if (eyes.size() == 2) {
            for (std::size_t i = 0; i < eyes.size(); ++i)
                for (auto parent = asset.nodes[indices[i]].parent; parent >= 0; parent = asset.nodes[parent].parent)
                    if (static_cast<std::size_t>(parent) == indices[1 - i])
                        throw std::invalid_argument("Gaze eye bones must be in independent branches");
        }
        bool moved = false;
        for (std::size_t i = 0; i < eyes.size(); ++i) {
            if (weight == 0 || eyes[i].maxAngleDegrees == 0) continue;
            if (const auto correction = gazeRotation(asset, result, indices[i], eyes[i], preset.gaze->targetModel, weight)) {
                result.local[indices[i]].rotation = *correction;
                moved = true;
            }
        }
        if (moved) resolveAssetPose(asset, result);
    }
    return result;
}
