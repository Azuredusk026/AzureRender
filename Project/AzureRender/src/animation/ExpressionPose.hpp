#pragma once
#include "assets/GltfLoader.hpp"
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>

struct ExpressionBoneDelta {
    std::string path;
    std::array<float,3> translation{};
    std::array<float,4> rotation{0,0,0,1};
};
struct ExpressionHumanoidRotation {
    std::string path;
    std::array<float,4> zero{0,0,0,1};
    std::array<std::array<float,3>,3> axes{};
    std::array<std::array<float,2>,3> rates{};
    std::array<float,3> offset{};
};
struct ExpressionMorphValue {
    std::string nodePath,targetId;
    float weight=0;
    bool additive=false;
};
struct ExpressionBoneLayer {
    std::string id;
    float weight = 1.F;
    std::vector<ExpressionBoneDelta> bones;
};
struct ExpressionEyeGaze {
    struct Eye {
        std::string path;
        std::array<float, 3> localForward{};
        float maxAngleDegrees = 0;
    };
    std::array<float, 3> targetModel{};
    std::vector<Eye> eyes;
};
struct RuntimeBoneLayer;
struct ExpressionPose {
    std::uint32_t schemaVersion=1;
    std::string id,skeletonFingerprint;
    std::vector<ExpressionBoneDelta> bones;
    std::vector<ExpressionMorphValue> morphs;
    std::vector<ExpressionHumanoidRotation> humanoidRotations;
    std::shared_ptr<const RuntimeBoneLayer> runtimeBones;
    std::vector<ExpressionBoneLayer> boneLayers;
    std::optional<ExpressionEyeGaze> gaze;
};
struct RuntimeBoneLayer {
    struct Bone {
        std::size_t index;
        std::string name;
        std::array<float, 4> rotation;
        std::optional<std::array<float, 3>> translation;
    };
    std::shared_ptr<const ExpressionPose> authored;
    float authoredWeight = 1;
    std::vector<Bone> bones;
};
[[nodiscard]] std::string expressionSkeletonFingerprint(const LoadedAsset&);
[[nodiscard]] ExpressionPose expressionPoseFromJson(const nlohmann::json&);
[[nodiscard]] nlohmann::json expressionPoseToJson(const ExpressionPose&);
[[nodiscard]] std::vector<float> morphOverridesFromJson(const std::string&);
[[nodiscard]] AssetPose applyExpressionPose(const LoadedAsset&,const AssetPose&,const ExpressionPose&,float weight=1);
