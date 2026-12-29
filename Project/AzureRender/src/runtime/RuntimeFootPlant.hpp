#pragma once

#include "animation/ExpressionPose.hpp"
#include "animation/FootPlant.hpp"
#include "animation/FootPlantBend.hpp"
#include "render/RenderContext.hpp"
#include "runtime/PhysicsWorld.hpp"

namespace azurerender {

struct RuntimeFootPlant {
    struct Leg {
        std::array<std::string, 3> names;
        std::array<std::size_t, 3> joints{};
        std::vector<Vector3> markers;
        std::string toeName;
        std::optional<std::size_t> toeJoint;
        std::vector<Vector3> toeMarkers;
        std::array<float,4> lockedToe{};
        Vector3 kneeAxis{}, forward{}, up{}, lockedForward{}, lockedUp{0,1,0};
        FootPlantState state;
        foot_plant::BendHistory bend;
        bool prepared = false;
    };
    struct Pelvis {
        std::string path;
        float maximumDrop = .08F, response = .05F, drop = 0;
        std::size_t index = 0;
    };
    struct ClipContact {
        std::array<std::array<float,2>,2> ranges;
        float overreachReleaseSeconds;
    };
    std::array<Leg, 2> legs;
    std::optional<Pelvis> pelvis;
    std::map<unsigned, ClipContact> phases;
    FootPlantSettings settings;
    std::optional<foot_plant::BendLimits> bendLimits;
    float probeDistance = .15F, soleClearance = 0, swingLift = 0, swingGrade = .08F;
    bool alignSlope = false, landingTransfer = false;
    bool wasSupported = false;
    std::shared_ptr<const LoadedAsset> mesh;
    std::optional<Vector3> previousRoot;
    Vector3 pole{};
    nlohmann::json observation;

    void reset();
    void bind(std::shared_ptr<const LoadedAsset> source);
};

std::shared_ptr<RuntimeFootPlant> readFootPlant(const nlohmann::json& config);

struct FootPlantFrame {
    RuntimeFootPlant& feet;
    const RuntimeLifecycle& runtime;
    const PhysicsWorld& physics;
    ecs::Entity entity;
    const NodeAnimationFrame& frame;
    const Matrix4& model;
    AssetPose& pose;
    double delta;

    struct Contact {
        float lift;
        Vector3 position, normal;
        std::optional<float> primaryLift;
        float height() const { return position[1]; }
    };
    struct LegInput {
        Vector3 ankle, sole;
        std::optional<Contact> contact;
        float confidence, upcoming;
        std::optional<Vector3> restingAnchor;
    };
    std::optional<Contact> query(const RuntimeFootPlant::Leg&, float ceiling, float normalY,
                                 Vector3 offset = {}) const;
    bool solve(RuntimeFootPlant::Leg&, const FootPlantTarget&, bool trackingAnchor);
    float pelvisDrop(const std::array<LegInput,2>&);
    void evaluate(RuntimeBoneLayer& layer, bool observe, std::uint32_t idle,
                  scene::SurfaceContacts* contacts = nullptr);
};

} // namespace azurerender
