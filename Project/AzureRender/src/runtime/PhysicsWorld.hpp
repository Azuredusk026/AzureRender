#pragma once
#include "runtime/RuntimeLifecycle.hpp"
#include "runtime/physics/PhysicsDescriptors.hpp"
#include "runtime/physics/MovementSample.hpp"
#include <array>
#include <map>
#include <memory>
#include <optional>
namespace azurerender {
struct PhysicsEvent { ecs::Entity trigger, other; bool entered; };
struct RayHit { ecs::Entity entity; float fraction; };
struct StaticSurfaceHit { ecs::Entity entity; std::array<float,3> position, normal; };
enum class SweepTriangleFaces { Front, Both };
struct CharacterMotion {
    float x = 0, z = 0;
    bool jump = false;
    bool velocity = false;
    // Input systems request a target speed. Explicit scripted velocities remain authoritative.
    bool steer = false;
};
class PhysicsWorld {
public:
    PhysicsWorld();
    ~PhysicsWorld();
    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;
    std::vector<PhysicsEvent> step(RuntimeLifecycle& runtime, float dt, const std::map<ecs::Entity, CharacterMotion>& motion);
    bool contains(ecs::Entity entity) const;
    bool grounded(ecs::Entity entity) const;
    std::optional<MovementSample> movement(ecs::Entity entity) const;
    std::optional<RayHit> raycast(const std::array<float, 3>& origin, const std::array<float, 3>& displacement) const;
    std::optional<RayHit> sphereSweep(const std::array<float,3>& origin, const std::array<float,3>& displacement,
        float radius, ecs::Entity ignore = ecs::kInvalidEntity, SweepTriangleFaces triangleFaces = SweepTriangleFaces::Front) const;
    std::optional<StaticSurfaceHit> staticSurfaceCrossing(const std::array<float,3>& origin,
        const std::array<float,3>& displacement, float minimumNormalY, float maximumNormalY,
        SweepTriangleFaces triangleFaces = SweepTriangleFaces::Front) const;
    std::optional<StaticSurfaceHit> staticSurfaceCrossingEdges(const std::vector<std::array<float,3>>& vertices,
        const std::vector<std::array<std::size_t,2>>& edges, float minY, float maxY,
        float minimumNormalY, float maximumNormalY,
        SweepTriangleFaces triangleFaces = SweepTriangleFaces::Front) const;
    std::optional<float> staticFloorHeight(const std::array<float,3>& point, float ceilingY, float minimumNormalY) const;
    std::array<float,3> velocity(ecs::Entity entity) const;
    // World-space displacement / dt from the last completed physics step.
    // External transform corrections are excluded; velocity() retains the
    // controller's integration velocity. No simulation step leaves this sample intact.
    std::array<float,3> actualVelocity(ecs::Entity entity) const;
    std::array<float,3> groundVelocity(ecs::Entity entity) const;
    void setMeshResolver(CollisionMeshResolver resolver, CollisionMeshFingerprintResolver fingerprintResolver = {}){
        meshResolver_=std::move(resolver);
        meshFingerprintResolver_=std::move(fingerprintResolver);
    }
    // Validation can cache immutable mesh shapes without allocating a simulation.
    bool backendActive() const noexcept { return static_cast<bool>(impl_); }
    void validateScene(RuntimeLifecycle&) const;
    void discardPreviousScene(const RuntimeLifecycle&) noexcept;
    void prepareSceneQueries(RuntimeLifecycle&);
    std::size_t constraintCount() const;
    std::optional<float> hingeAngle(ecs::Entity) const;
private:
    void synchronizeBodies(RuntimeLifecycle&, float dt);
    CollisionMeshResolver meshResolver_;
    CollisionMeshFingerprintResolver meshFingerprintResolver_;
    struct Impl;
    struct ValidatedShapes;
    mutable std::unique_ptr<ValidatedShapes> shapes_;
    std::unique_ptr<Impl> impl_;
};
}
