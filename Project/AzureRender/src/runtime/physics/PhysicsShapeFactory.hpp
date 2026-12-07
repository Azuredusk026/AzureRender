#pragma once
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
#include "PhysicsDescriptors.hpp"
#include <functional>
namespace azurerender {
JPH::RefConst<JPH::Shape> createPhysicsShape(const game::RigidBody&,const std::array<float,3>& scale,const CollisionMeshResolver&);
// The caller validates the rigid body and scale before constructing a mesh.
JPH::RefConst<JPH::Shape> createPhysicsMeshShape(const CollisionMesh&,const std::array<float,3>& scale);
class AssetDatabase;
class RuntimeLifecycle;
// Count the validated mesh bodies and distinct Jolt shapes for this world.
std::pair<std::size_t,std::size_t> inspectCollisionShapes(RuntimeLifecycle&,const CollisionMeshResolver&);
CollisionMeshResolver collisionMeshAssets(const AssetDatabase& assets);
CollisionMeshFingerprintResolver collisionMeshAssetFingerprints(const AssetDatabase& assets);
}
