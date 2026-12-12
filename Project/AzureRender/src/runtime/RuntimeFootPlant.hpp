#pragma once

#include "animation/FootSole.hpp"
#include "animation/ExpressionPose.hpp"
#include "runtime/PhysicsWorld.hpp"
#include "runtime/GameComponents.hpp"
#include "render/RenderContext.hpp"

namespace azurerender {

struct RuntimeFootPlant {
    struct Leg {
        std::array<std::string, 3> names;
        Vector3 sole;
        std::optional<Vector3> heel;
        std::string toe;
        std::array<std::size_t, 3> joints{};
        std::optional<std::size_t> toeJoint;
        std::vector<std::size_t> soleVertices;
        BoundShoeEdges shoeEdges;
        std::optional<Vector3> tangentOffset;
        std::optional<float> soleAnkleFloor;
        struct SwingSample {
            Vector3 ankle;
            std::array<Vector3,5> patch;
            Vector3 appliedAnkle{};
            std::array<Vector3,2> appliedAxes{};
            bool raisedPath = false;
            bool held = false;
        };
        std::optional<SwingSample> previousSwing;
        struct Landing {
            Vector3 forward;
            float ankleY, offset, timeLeft;
        };
        std::optional<Landing> landing;
        float soleLift = 0;
        std::optional<Vector3> patchOffset;
        std::array<Vector3, 2> patchAxes{};
        struct PlanarContact {
            ecs::Entity body;
            PlanarSoleSupport plane;
        };
        std::optional<PlanarContact> planarContact;
        FootPlantState state;
        std::array<Vector3, 2> axes{};
        foot_plant::Rotation toeRotation{};
        float heightAtContact = 0;
        float timeInContact = 0;
        struct RiserCache {
            std::uint64_t sceneRevision = 0;
            Matrix4 ankleWorld{};
            Vector3 goalPos{};
            std::array<float, 2> morph{};
            std::optional<Vector3> result;
        };
        std::optional<RiserCache> riserCache;
    };
    struct Pelvis {
        std::string path;
        float maximumDrop, responseSeconds;
        std::size_t index = 0;
        float drop = 0;
    };
    std::optional<Pelvis> pelvis;
    bool alignSlope = false;
    FootPlantSettings settings;
    std::array<Leg, 2> legs;
    struct ClipContact {
        std::array<std::array<float, 2>, 2> ranges;
        float overreachReleaseSeconds;
    };
    std::map<std::uint32_t, ClipContact> phases;
    float probeDistance = .15F;
    struct Footprint {
        float minimumWeight, bindBand, maximumLift;
        std::optional<SwingSoleSettings> swing;
        float maximumTangentOffset = 0;
    };
    std::optional<Footprint> footprint;
    std::shared_ptr<const LoadedAsset> mesh;
    std::optional<Vector3> previousRoot;
    bool previouslySupported = false;
    nlohmann::json observation;

    void reset();
    void bind(std::shared_ptr<const LoadedAsset> asset);
};

std::shared_ptr<RuntimeFootPlant> readFootPlant(const nlohmann::json& config);

struct FootLegResult;

struct FootPlantFrame {
    RuntimeFootPlant& feet;
    const RuntimeLifecycle& runtime;
    const PhysicsWorld& physics;
    ecs::Entity entity;
    const NodeAnimationFrame& frame;
    const Matrix4& model;
    AssetPose& pose;
    double delta;
    const LoadedAsset& asset = *feet.mesh;
    const game::Character* character = runtime.world().tryGet<game::Character>(entity);
    const ecs::TransformComponent* transform = runtime.world().tryGet<ecs::TransformComponent>(entity);
    bool grounded = character && transform && physics.grounded(entity);
    bool supported = grounded && internal::vectorLength(physics.groundVelocity(entity)) < .02F;
    float capsuleBase = character && transform ? transform->translation[1] +
        character->centerOffset - character->radius - character->halfHeight : 0.F;
    const SwingSoleSettings* terrainSwing = feet.footprint && feet.footprint->swing ? &*feet.footprint->swing : nullptr;
    std::optional<float> landingFloor;
    bool approachingFloor = false;
    Vector3 landingForward{};
    FootPlantSettings settings = feet.settings;
    bool settled = false;

    std::optional<std::pair<float,ecs::Entity>> surfaceHit(const Vector3& point) const;
    std::optional<std::pair<float,ecs::Entity>> nearbySurface(const Vector3& point) const;
    std::optional<float> surfaceHeight(const Vector3& point) const;
    void lowerPelvis(RuntimeBoneLayer& layer);
    void solveStance(RuntimeFootPlant::Leg& leg, FootLegResult& result, float confidence);
    void solveSwing(RuntimeFootPlant::Leg& leg, FootLegResult& result);
    void evaluate(RuntimeBoneLayer& layer, bool observe, std::uint32_t idle);
};

struct FootLegResult {
    bool corrected = false;
    float supportGeometryLift = 0;
    float swingLift = 0;
    float swingLead = 0;
    bool landingPrepared = false;
    float landingOffset = 0;
    bool landingRecovery = false;
    bool swingStepBlocked = false;
    SwingStepBlock swingStepBlock = SwingStepBlock::None;
    bool swingStepDetour = false;
    bool swingStepHeld = false;
    float swingStepForecast = 0;
    std::optional<float> swingStepRetainedTread;
};

} // namespace azurerender
