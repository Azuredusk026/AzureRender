#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayerInterfaceTable.h>
#include <Jolt/Physics/Collision/ObjectLayerPairFilterTable.h>
#include <Jolt/Physics/Collision/BroadPhase/ObjectVsBroadPhaseLayerFilterTable.h>
#include "runtime/PhysicsWorld.hpp"
#include "runtime/GameComponents.hpp"
#include "runtime/physics/PhysicsShapeFactory.hpp"
#include "runtime/physics/CharacterMotor.hpp"
#include "scene/TransformMath.hpp"
#include "scene/TransformParity.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <set>
#include <string_view>
namespace azurerender {
namespace {
JPH::Vec3 vec(const std::array<float, 3>& value) { return {value[0], value[1], value[2]}; }
std::array<float, 3> array(JPH::Vec3Arg value) { return {value.GetX(), value.GetY(), value.GetZ()}; }
JPH::Quat rotation(const std::array<float, 3>& value) {
    constexpr float radians = 0.017453292519943295F;
    return JPH::Quat::sEulerAngles(vec(value) * radians);
}
struct JoltRegistration {
    JoltRegistration() { JPH::RegisterDefaultAllocator(); JPH::Factory::sInstance = new JPH::Factory(); JPH::RegisterTypes(); }
    ~JoltRegistration() { JPH::UnregisterTypes(); delete JPH::Factory::sInstance; JPH::Factory::sInstance = nullptr; }
};
void initializeJolt() { static JoltRegistration registration; static_cast<void>(registration); }

// Scene nodes keep local TRS in ECS. Cache the authored links, resolving live
// ancestors so edits, removed parents and newly spawned meshes are observed.
class MeshHierarchy {
    std::map<std::string,std::string> parents_;
public:
    std::optional<internal::Matrix4> placement(RuntimeLifecycle& runtime, ecs::Entity entity,
                                               const ecs::TransformComponent& local) {
        const auto id = runtime.nodeId(entity);
        if (id.empty()) return {};
        if (!parents_.count(id)) {
            for (const auto& node : runtime.snapshotScene().nodes)
                parents_[node.id] = node.parentId;
        }
        auto link = parents_.find(id);
        std::optional<internal::Matrix4> matrix;
        while (link != parents_.end() && !link->second.empty()) {
            const auto parent = runtime.entity(link->second);
            const auto* transform = runtime.world().tryGet<ecs::TransformComponent>(parent);
            if (!transform) break;
            if (!matrix) matrix = scene::composeTrs(local.translation,local.rotation,local.scale);
            matrix = internal::multiply(scene::composeTrs(transform->translation,transform->rotation,
                                                           transform->scale), *matrix);
            link = parents_.find(link->second);
        }
        return matrix;
    }
};

struct MeshPlacement {
    std::array<float,3> position, angles, scale;
    std::optional<internal::Matrix4> basis;

    CollisionMeshResolver resolver(const CollisionMeshResolver& assets) const {
        if (!assets) return {};
        if (!basis) return std::cref(assets);
        return [&assets, linear=*basis](const std::string& reference) {
            auto triangles = assets(reference);
            const auto determinant = scene::linearDeterminant(linear);
            if (!std::isfinite(determinant) || determinant == 0)
                throw std::invalid_argument("Singular collision mesh hierarchy");
            for (auto& triangle : triangles) {
                for (auto& vertex : triangle) vertex = internal::transformPosition(linear,vertex);
                if (determinant < 0) std::swap(triangle[1],triangle[2]);
            }
            return triangles;
        };
    }
};

MeshPlacement bodyPlacement(RuntimeLifecycle& runtime, MeshHierarchy& hierarchy, ecs::Entity entity,
                            const ecs::TransformComponent& local, const game::RigidBody& settings) {
    MeshPlacement result{local.translation,local.rotation,local.scale,{}};
    if (settings.shape != "mesh") return result;
    result.basis = hierarchy.placement(runtime,entity,local);
    if (result.basis) {
        validateRigidBody(settings,local.scale);
        auto& basis = *result.basis;
        for (float value : basis)
            if (!std::isfinite(value)) throw std::invalid_argument("Nonfinite collision mesh hierarchy");
        result.position = {basis[12],basis[13],basis[14]};
        basis[12] = basis[13] = basis[14] = 0;
        result.angles = {};
        result.scale = {1,1,1};
    }
    return result;
}

// Ref-counted immutable shapes are shared by the validation cache and bodies.
// Retain only meshes validated for the latest scene, within a fixed geometry budget.
class CollisionShapeCache {
    struct Entry {
        std::string mesh;
        std::array<float,3> scale;
        std::optional<internal::Matrix4> basis;
        std::optional<CollisionMeshFingerprint> fingerprint;
        std::shared_ptr<const CollisionMesh> source;
        std::size_t triangleCount = 0;
        JPH::RefConst<JPH::Shape> shape;
    };
    static constexpr std::size_t kMaxEntries = 512;
    static constexpr std::size_t kMaxTriangles = 2 * 1024 * 1024;
    std::vector<Entry> entries_;
    std::size_t triangles_ = 0;

    const Entry* findByFingerprint(const std::string& mesh, const std::array<float,3>& scale,
        const std::optional<internal::Matrix4>& basis, const CollisionMeshFingerprint& fingerprint) const {
        const auto match = std::find_if(entries_.begin(), entries_.end(), [&](const auto& entry) {
            return entry.fingerprint && *entry.fingerprint == fingerprint
                && entry.mesh == mesh && entry.scale == scale && entry.basis == basis;
        });
        return match != entries_.end() ? &*match : nullptr;
    }
    const Entry* find(const std::string& mesh, const std::array<float,3>& scale,
        const std::optional<internal::Matrix4>& basis, const CollisionMesh& source) const {
        static_assert(sizeof(CollisionTriangle) == sizeof(float)*9);
        const auto match = std::find_if(entries_.begin(), entries_.end(), [&](const auto& entry) {
            return entry.mesh == mesh && entry.scale == scale && entry.basis == basis
                && entry.source && entry.source->size() == source.size()
                && std::memcmp(entry.source->data(), source.data(), source.size()*sizeof(CollisionTriangle)) == 0;
        });
        return match != entries_.end() ? &*match : nullptr;
    }
public:
    JPH::RefConst<JPH::Shape> validate(const game::RigidBody& body, const std::array<float,3>& scale,
        const std::optional<internal::Matrix4>& basis, const CollisionMeshResolver& resolver,
        const CollisionMeshFingerprintResolver& fingerprintResolver, const CollisionShapeCache& previous) {
        validateRigidBody(body,scale);
        if (!resolver) throw std::invalid_argument("Static mesh collision requires an asset resolver");
        std::optional<CollisionMeshFingerprint> fingerprint;
        if (fingerprintResolver) {
            fingerprint = fingerprintResolver(body.mesh);
            if (fingerprint) {
                if (const auto* current = findByFingerprint(body.mesh, scale, basis, *fingerprint)) return current->shape;
                if (const auto* cached = previous.findByFingerprint(body.mesh, scale, basis, *fingerprint)) {
                    if (entries_.size() < kMaxEntries && cached->triangleCount <= kMaxTriangles - triangles_) {
                        entries_.push_back(*cached);
                        triangles_ += cached->triangleCount;
                    }
                    return cached->shape;
                }
            }
        }
        // Resolve live geometry when no matching fingerprint cache entry exists.
        auto source = resolver(body.mesh);
        if (const auto* current = find(body.mesh,scale,basis,source)) return current->shape;
        const auto* cached = previous.find(body.mesh,scale,basis,source);
        const auto shape = cached ? cached->shape : createPhysicsMeshShape(source,scale);
        const auto count = cached ? cached->triangleCount : source.size();
        if (entries_.size() >= kMaxEntries || count > kMaxTriangles-triangles_) return shape;

        auto retained = cached ? cached->source : (fingerprint ? std::shared_ptr<const CollisionMesh>{} : std::make_shared<const CollisionMesh>(std::move(source)));
        entries_.push_back({body.mesh,scale,basis,std::move(fingerprint),std::move(retained),count,shape});
        triangles_ += count;
        return shape;
    }
};
}
struct PhysicsWorld::ValidatedShapes {
    CollisionShapeCache cache;
};

struct PhysicsWorld::Impl {
    const RuntimeLifecycle* owner;
    std::uint64_t revision;
    bool matches(const RuntimeLifecycle& runtime) const noexcept {
        return owner == &runtime && revision == runtime.sceneRevision();
    }
    JPH::BroadPhaseLayerInterfaceTable broad{2, 2};
    JPH::ObjectLayerPairFilterTable pairs{2};
    std::unique_ptr<JPH::ObjectVsBroadPhaseLayerFilterTable> filter;
    JPH::PhysicsSystem system;
    JPH::TempAllocatorImpl allocator{16 * 1024 * 1024};
    JPH::JobSystemSingleThreaded jobs{1024};
    struct Body { JPH::BodyID id; std::string node; game::RigidBody settings; std::array<float, 3> position; std::array<float, 3> angles; std::array<float, 3> scale; std::optional<internal::Matrix4> basis; };
    struct PushPolicy final : JPH::CharacterContactListener {
        void OnContactAdded(const JPH::CharacterVirtual* actor, const JPH::CharacterContact&,
                            JPH::CharacterContactSettings& contact) override {
            contact.mCanReceiveImpulses = actor->GetMaxStrength() > 0;
        }
        void OnContactPersisted(const JPH::CharacterVirtual* actor, const JPH::CharacterContact& hit,
                                JPH::CharacterContactSettings& contact) override {
            OnContactAdded(actor, hit, contact);
        }
    } pushPolicy;
    struct Character {
        JPH::Ref<JPH::CharacterVirtual> value;
        std::string node;
        game::Character settings;
        std::array<float,3> actualVelocity{};
        motor::History history{};
    };
    std::map<ecs::Entity, Body> bodies;
    std::map<ecs::Entity, Character> characters;
    struct HingeState {JPH::Ref<JPH::TwoBodyConstraint> value;ecs::Entity a,b;game::Hinge settings;};
    std::map<ecs::Entity,HingeState> hinges;
    std::set<std::pair<ecs::Entity, ecs::Entity>> contacts;
    MeshHierarchy hierarchy;
    float cachedSphereRadius = -1.0F;
    JPH::RefConst<JPH::Shape> cachedSphereShape;
    explicit Impl(const RuntimeLifecycle& runtime) : owner(&runtime), revision(runtime.sceneRevision()) {
        broad.MapObjectToBroadPhaseLayer(0, JPH::BroadPhaseLayer(0)); broad.MapObjectToBroadPhaseLayer(1, JPH::BroadPhaseLayer(1));
        pairs.EnableCollision(0, 1); pairs.EnableCollision(1, 1);
        filter = std::make_unique<JPH::ObjectVsBroadPhaseLayerFilterTable>(broad, 2, pairs, 2);
        system.Init(4096, 0, 4096, 4096, broad, *filter, pairs);
    }
    void removeBody(ecs::Entity entity) {
        for(auto it=hinges.begin();it!=hinges.end();)if(it->second.a==entity||it->second.b==entity){system.RemoveConstraint(it->second.value);it=hinges.erase(it);}else ++it;
        const auto id = bodies.at(entity).id; system.GetBodyInterface().RemoveBody(id); system.GetBodyInterface().DestroyBody(id); bodies.erase(entity);
    }
    ~Impl() { characters.clear(); while (!bodies.empty()) removeBody(bodies.begin()->first); }
};
PhysicsWorld::PhysicsWorld() = default;
PhysicsWorld::~PhysicsWorld() = default;
std::size_t PhysicsWorld::constraintCount() const { return impl_ ? impl_->hinges.size() : 0; }
std::optional<float> PhysicsWorld::hingeAngle(ecs::Entity entity) const{
    if (!impl_) return {};
    const auto found=impl_->hinges.find(entity);if(found==impl_->hinges.end())return {};
    return JPH::RadiansToDegrees(static_cast<const JPH::HingeConstraint*>(found->second.value.GetPtr())->GetCurrentAngle());
}
namespace {
template<class T>
bool hasComponents(const ecs::World& world) noexcept {
    const auto* array = world.findComponentArray<T>();
    return array && array->size() != 0;
}

bool needsPhysics(const RuntimeLifecycle& runtime) noexcept {
    const auto& world = runtime.world();
    return hasComponents<game::RigidBody>(world) || hasComponents<game::Character>(world) ||
           hasComponents<game::Hinge>(world);
}

using ValidatedMeshShapes = std::map<ecs::Entity, JPH::RefConst<JPH::Shape>>;

void validateSceneShapes(RuntimeLifecycle& runtime, const CollisionMeshResolver& resolver,
    const CollisionMeshFingerprintResolver& fingerprintResolver,
    MeshHierarchy& hierarchy, ValidatedMeshShapes* meshes, const CollisionShapeCache& previous, CollisionShapeCache& next) {
    const auto* setting = std::getenv("AZURERENDER_REUSE_COLLISION_MESH_SHAPES");
    const bool reuse = !setting || std::string_view(setting) != "0";
    auto& world=runtime.world();
    world.each<ecs::TransformComponent,game::RigidBody>([&](auto entity,const auto& transform,const auto& settings){
        if(world.has<game::Character>(entity))throw std::invalid_argument("Character and rigid body are mutually exclusive");
        const auto pose = bodyPlacement(runtime,hierarchy,entity,transform,settings);
        const auto resolve = pose.resolver(resolver);
        auto shape = reuse && settings.shape == "mesh"
            ? next.validate(settings,pose.scale,pose.basis,resolve,fingerprintResolver,previous)
            : createPhysicsShape(settings, pose.scale, resolve);
        if (meshes && settings.shape == "mesh") meshes->emplace(entity, std::move(shape));
    });
    world.each<game::Hinge>([&](auto,const auto& settings){
        validateHinge(settings);const auto a=runtime.entity(settings.bodyA),b=runtime.entity(settings.bodyB);
        const auto* first=world.tryGet<game::RigidBody>(a);const auto* second=world.tryGet<game::RigidBody>(b);
        if(!first||!second||(!first->dynamic&&!second->dynamic)||first->trigger||second->trigger)throw std::invalid_argument("Hinge requires two rigid bodies, one dynamic, without sensors");
    });
}
}
std::pair<std::size_t,std::size_t> inspectCollisionShapes(RuntimeLifecycle& runtime,const CollisionMeshResolver& resolver) {
    initializeJolt();
    MeshHierarchy hierarchy;
    CollisionShapeCache previous, next;
    ValidatedMeshShapes meshes;
    validateSceneShapes(runtime,resolver,{},hierarchy,&meshes,previous,next);
    std::set<const JPH::Shape*> unique;
    for (const auto& entry:meshes) unique.insert(entry.second.GetPtr());
    return {meshes.size(),unique.size()};
}
void PhysicsWorld::validateScene(RuntimeLifecycle& runtime) const {
    if (!needsPhysics(runtime)) {
        shapes_.reset();
        return;
    }
    initializeJolt();
    auto next = std::make_unique<ValidatedShapes>();
    MeshHierarchy hierarchy;
    const CollisionShapeCache empty;
    validateSceneShapes(runtime, meshResolver_, meshFingerprintResolver_, hierarchy, nullptr,
                        shapes_ ? shapes_->cache : empty, next->cache);
    shapes_ = std::move(next);
}

void PhysicsWorld::discardPreviousScene(const RuntimeLifecycle& runtime) noexcept {
    if (impl_ && !impl_->matches(runtime)) impl_.reset();
    if (!needsPhysics(runtime)) shapes_.reset();
}

void PhysicsWorld::prepareSceneQueries(RuntimeLifecycle& runtime) {
    if (!impl_ || !impl_->matches(runtime)) synchronizeBodies(runtime, 0);
}

void PhysicsWorld::synchronizeBodies(RuntimeLifecycle& runtime, float dt) {
    std::optional<ValidatedMeshShapes> validatedMeshes;
    const bool rebuilt = !impl_ || !impl_->matches(runtime);
    if (rebuilt) {
        // An empty level can still gain bodies without changing its revision.
        // Recheck the component arrays until a simulation actually exists.
        if (!needsPhysics(runtime)) {
            impl_.reset();
            shapes_.reset();
            return;
        }
        initializeJolt();
        const auto* reuse = std::getenv("AZURERENDER_REUSE_VALIDATED_PHYSICS_SHAPES");
        if (!reuse || std::string_view(reuse) != "0") validatedMeshes.emplace();
        auto shapes = std::make_unique<ValidatedShapes>();
        MeshHierarchy hierarchy;
        const CollisionShapeCache empty;
        validateSceneShapes(runtime, meshResolver_, meshFingerprintResolver_, hierarchy,
                            validatedMeshes ? &*validatedMeshes : nullptr,
                            shapes_ ? shapes_->cache : empty, shapes->cache);
        auto next = std::make_unique<Impl>(runtime);
        next->hierarchy = std::move(hierarchy);
        shapes_ = std::move(shapes);
        impl_ = std::move(next);
    }
    auto& p = *impl_; auto& world = runtime.world(); auto& bi = p.system.GetBodyInterface();
    for (auto it = p.characters.begin(); it != p.characters.end();) {
        const auto* actor=world.tryGet<game::Character>(it->first);
        if (!actor || !world.has<ecs::TransformComponent>(it->first) ||
            runtime.nodeId(it->first)!=it->second.node || actor->inertialMovement!=it->second.settings.inertialMovement) {
            world.removeComponent<game::MovementBlackboard>(it->first);
            it=p.characters.erase(it);
        } else ++it;
    }
    std::vector<ecs::Entity> deleted;
    for (const auto& body : p.bodies) if (!world.has<game::RigidBody>(body.first) || runtime.nodeId(body.first) != body.second.node) deleted.push_back(body.first);
    for (auto entity : deleted) p.removeBody(entity);
    world.each<ecs::TransformComponent, game::RigidBody>([&](auto entity, auto& transform, const auto& settings) {
        if (world.has<game::Character>(entity)) throw std::invalid_argument("Character and rigid body are mutually exclusive");
        const auto pose = bodyPlacement(runtime,p.hierarchy,entity,transform,settings);
        validateRigidBody(settings,pose.scale);
        auto existing = p.bodies.find(entity);
        JPH::RefConst<JPH::Shape> shape;
        if (existing != p.bodies.end() && (existing->second.settings.halfExtent != settings.halfExtent
            || existing->second.settings.mass != settings.mass
            || existing->second.settings.dynamic != settings.dynamic || existing->second.settings.kinematic != settings.kinematic || existing->second.settings.trigger != settings.trigger || existing->second.scale != pose.scale || existing->second.basis != pose.basis
            || existing->second.settings.shape!=settings.shape || existing->second.settings.radius!=settings.radius || existing->second.settings.halfHeight!=settings.halfHeight || existing->second.settings.mesh!=settings.mesh)) {
            shape = createPhysicsShape(settings,pose.scale,pose.resolver(meshResolver_));
            p.removeBody(entity); existing = p.bodies.end();
        }
        if (existing == p.bodies.end()) {
            if (validatedMeshes) {
                const auto mesh = validatedMeshes->find(entity);
                if (mesh != validatedMeshes->end()) shape = mesh->second;
            }
            if (!shape.GetPtr()) shape = createPhysicsShape(settings, pose.scale, pose.resolver(meshResolver_));
            JPH::BodyCreationSettings create(shape, JPH::RVec3(vec(pose.position)), rotation(pose.angles),
                settings.dynamic ? JPH::EMotionType::Dynamic : settings.kinematic ? JPH::EMotionType::Kinematic : JPH::EMotionType::Static, settings.dynamic || settings.kinematic || settings.trigger ? 1 : 0);
            create.mIsSensor = settings.trigger;
            if (settings.dynamic && settings.mass>0) {
                create.mOverrideMassProperties=JPH::EOverrideMassProperties::CalculateInertia;
                create.mMassPropertiesOverride.mMass=settings.mass;
            }
            const auto id = bi.CreateAndAddBody(create, JPH::EActivation::Activate);
            if (id.IsInvalid()) throw std::runtime_error("Jolt body capacity exceeded");
            bi.SetUserData(id, entity); p.bodies.emplace(entity, Impl::Body{id, runtime.nodeId(entity), settings, pose.position, pose.angles, pose.scale, pose.basis});
        } else if (settings.kinematic) {
            bi.MoveKinematic(existing->second.id,JPH::RVec3(vec(transform.translation)),rotation(transform.rotation),dt);
            existing->second.position = transform.translation; existing->second.angles = transform.rotation;
        } else if (!settings.dynamic) {
            if (existing->second.position != pose.position || existing->second.angles != pose.angles) {
                bi.SetPositionAndRotation(existing->second.id, JPH::RVec3(vec(pose.position)), rotation(pose.angles), JPH::EActivation::DontActivate);
                existing->second.position = pose.position; existing->second.angles = pose.angles;
            }
        }
    });
    if (rebuilt) p.system.OptimizeBroadPhase();
}

std::vector<PhysicsEvent> PhysicsWorld::step(RuntimeLifecycle& runtime, float dt, const std::map<ecs::Entity, CharacterMotion>& motions) {
    if (!std::isfinite(dt) || dt <= 0) throw std::invalid_argument("Physics dt must be finite and positive");
    synchronizeBodies(runtime,dt);
    if (!impl_) return {};
    auto& p = *impl_; auto& world = runtime.world(); auto& bi = p.system.GetBodyInterface();
    for(auto it=p.hinges.begin();it!=p.hinges.end();)if(!world.has<game::Hinge>(it->first)||!p.bodies.count(it->second.a)||!p.bodies.count(it->second.b)){
        p.system.RemoveConstraint(it->second.value);it=p.hinges.erase(it);
    }else ++it;
    world.each<game::Hinge>([&](auto entity,const auto& settings){
        validateHinge(settings);const auto a=runtime.entity(settings.bodyA),b=runtime.entity(settings.bodyB);
        if(!p.bodies.count(a)||!p.bodies.count(b))return; // Live endpoint deletion releases the constraint.
        const auto* first=world.tryGet<game::RigidBody>(a);const auto* second=world.tryGet<game::RigidBody>(b);
        if((!first->dynamic&&!second->dynamic)||first->trigger||second->trigger)throw std::invalid_argument("Hinge requires a dynamic body and nonsensor endpoints");
        auto found=p.hinges.find(entity);
        if(found!=p.hinges.end()){
            const auto& old=found->second.settings;
            if(found->second.a==a&&found->second.b==b&&old.axis==settings.axis&&old.normal==settings.normal&&old.anchorA==settings.anchorA&&old.anchorB==settings.anchorB&&old.minimumAngle==settings.minimumAngle&&old.maximumAngle==settings.maximumAngle)return;
            p.system.RemoveConstraint(found->second.value);p.hinges.erase(found);
        }
        JPH::HingeConstraintSettings create;
        const auto point=[&](ecs::Entity endpoint,const auto& anchor) {
            const auto& body=p.bodies.at(endpoint);
            const auto offset=body.basis ? vec(internal::transformPosition(*body.basis,anchor))
                                         : vec(anchor)*vec(body.scale);
            return bi.GetPosition(body.id)+bi.GetRotation(body.id)*offset;
        };
        create.mPoint1=point(a,settings.anchorA);create.mPoint2=point(b,settings.anchorB);
        create.mHingeAxis1=create.mHingeAxis2=vec(settings.axis).Normalized();create.mNormalAxis1=create.mNormalAxis2=vec(settings.normal).Normalized();
        create.mLimitsMin=JPH::DegreesToRadians(settings.minimumAngle);create.mLimitsMax=JPH::DegreesToRadians(settings.maximumAngle);
        JPH::Ref<JPH::TwoBodyConstraint> constraint=bi.CreateConstraint(&create,p.bodies.at(a).id,p.bodies.at(b).id);
        if(!constraint)throw std::runtime_error("Cannot create hinge constraint");
        p.system.AddConstraint(constraint);p.hinges.emplace(entity,Impl::HingeState{constraint,a,b,settings});
        bi.ActivateBody(p.bodies.at(b).id);
    });
    world.each<ecs::TransformComponent, game::Character>([&](auto entity, auto& transform, const auto& settings) {
        if (!(settings.radius > 0 && settings.halfHeight > 0)) throw std::invalid_argument("Invalid character shape");
        auto found = p.characters.find(entity);
        if (found != p.characters.end() && (found->second.settings.radius != settings.radius || found->second.settings.halfHeight != settings.halfHeight
            || found->second.settings.centerOffset != settings.centerOffset || found->second.settings.maximumSlope != settings.maximumSlope)) {
            p.characters.erase(found); found = p.characters.end();
        }
        // Jolt measures the support plane from the feet. ECS retains the authored model pivot.
        const float halfExtent = settings.halfHeight + settings.radius;
        const auto up = JPH::Vec3::sAxisY();
        const auto pivotToFeet = up * (settings.centerOffset - halfExtent);
        const JPH::RVec3 feet(vec(transform.translation) + pivotToFeet);
        if (found == p.characters.end()) {
            JPH::CharacterVirtualSettings create;
            create.mShape = new JPH::CapsuleShape(settings.halfHeight, settings.radius);
            create.mShapeOffset = up * halfExtent;
            constexpr float innerScale = .9F; // Jolt CharacterBaseTest::cInnerShapeFraction
            create.mInnerBodyShape = new JPH::CapsuleShape(settings.halfHeight * innerScale, settings.radius * innerScale);
            create.mInnerBodyLayer = 1;
            create.mSupportingVolume = JPH::Plane(up, -settings.radius);
            create.mMaxSlopeAngle = JPH::DegreesToRadians(settings.maximumSlope);
            JPH::Ref<JPH::CharacterVirtual> actor = new JPH::CharacterVirtual(&create, feet, JPH::Quat::sIdentity(), entity, &p.system);
            actor->SetListener(&p.pushPolicy);
            found = p.characters.emplace(entity, Impl::Character{actor, runtime.nodeId(entity), settings}).first;
        }
        auto& state = found->second;
        auto& character = *state.value;
        auto& history = state.history;
        character.SetMass(settings.mass);
        character.SetMaxStrength(settings.pushForce);
        const auto broad = p.system.GetDefaultBroadPhaseLayerFilter(1);
        const auto layers = p.system.GetDefaultLayerFilter(1);
        if (!history.tick || (character.GetPosition() - feet).LengthSq() > 1.e-6F) {
            history = {};
            state.actualVelocity = {};
            character.SetPosition(feet);
            character.SetLinearVelocity(JPH::Vec3::sZero());
            character.RefreshContacts(broad, layers, {}, {}, p.allocator);
        }
        using Ground = JPH::CharacterBase::EGroundState;
        character.UpdateGroundVelocity();
        const auto support = character.GetGroundVelocity();
        const float vertical = character.GetLinearVelocity().Dot(up);
        const bool walking = character.GetGroundState() == Ground::OnGround && vertical - support.Dot(up) < .1F;
        const auto requested = motions.find(entity);
        const auto move = requested == motions.end() ? CharacterMotion{} : requested->second;
        const auto previous = walking ? history.last.velocity : state.actualVelocity;
        const auto desired = motor::intent(settings, previous, move.x, move.z, move.velocity,
            move.steer || requested == motions.end(), walking, transform.rotation[1], dt);
        const bool launched = motor::consumeJump(history, settings, move.jump, walking, dt);
        auto velocity = walking ? support : up * vertical;
        if (launched) velocity = (walking ? support : JPH::Vec3::sZero()) + up * settings.jumpSpeed;
        auto gravity = p.system.GetGravity();
        // Once braking finishes, static friction cancels the downhill
        // component. Keep the normal load and the support's own velocity.
        if (settings.inertialMovement && walking && !launched && desired[0] == 0 && desired[2] == 0) {
            const auto normal = character.GetGroundNormal();
            gravity = normal * gravity.Dot(normal);
        }
        velocity += vec(desired) + gravity * dt;
        character.SetLinearVelocity(velocity);

        // ExtendedUpdate owns steep-slope projection, stair traversal and floor adhesion.
        JPH::CharacterVirtual::ExtendedUpdateSettings update;
        update.mWalkStairsStepUp = up * settings.stepHeight;
        if (launched) update.mStickToFloorStepDown = JPH::Vec3::sZero();
        const auto startPosition = character.GetPosition();
        character.ExtendedUpdate(dt, p.system.GetGravity(), update, broad, layers, {}, {}, p.allocator);
        state.actualVelocity = array(JPH::Vec3(character.GetPosition() - startPosition) / dt);
        const auto ground = character.GetGroundState();
        const bool supported = ground == Ground::OnGround && !launched;
        const bool steep = ground == Ground::OnSteepGround;
        motor::record(history, state.actualVelocity,
            supported ? array(character.GetGroundVelocity()) : motor::Vector{},
            supported || steep ? array(character.GetGroundNormal()) : motor::Vector{0,1,0},
            supported, steep, launched, velocity.Dot(up), transform.rotation[1] + settings.forwardYaw, dt);
        transform.translation = array(JPH::Vec3(character.GetPosition()) - pivotToFeet);
    });
    const auto result = p.system.Update(dt, 1, &p.allocator, &p.jobs);
    if (result != JPH::EPhysicsUpdateError::None) throw std::runtime_error("Jolt update capacity exceeded");
    for (const auto& [entity,actor] : p.characters)
        if (actor.settings.inertialMovement) world.addComponent(entity,actor.history.last);
    for (const auto& body : p.bodies) if (body.second.settings.dynamic) {
        auto* transform = world.tryGet<ecs::TransformComponent>(body.first);
        transform->translation = array(JPH::Vec3(bi.GetPosition(body.second.id)));
        transform->rotation = array(bi.GetRotation(body.second.id).GetEulerAngles() * 57.295779513F);
    }
    // Sensors use Jolt narrow-phase overlap queries, including virtual-character inner bodies.
    std::set<std::pair<ecs::Entity, ecs::Entity>> contacts;
    for (const auto& sensor : p.bodies) if (sensor.second.settings.trigger) {
        const auto shape = bi.GetTransformedShape(sensor.second.id);
        JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> hits;
        p.system.GetNarrowPhaseQuery().CollideShape(shape.mShape, shape.GetShapeScale(), shape.GetCenterOfMassTransform(), {}, JPH::RVec3::sZero(), hits);
        for (const auto& hit : hits.mHits) {
            const auto other = static_cast<ecs::Entity>(bi.GetUserData(hit.mBodyID2));
            if (other != sensor.first && (p.characters.count(other) || (p.bodies.count(other) && p.bodies.at(other).settings.dynamic)))
                contacts.insert({sensor.first, other});
        }
    }
    std::vector<PhysicsEvent> events;
    for (const auto& contact : contacts) if (!p.contacts.count(contact)) events.push_back({contact.first, contact.second, true});
    for (const auto& contact : p.contacts) if (!contacts.count(contact)) events.push_back({contact.first, contact.second, false});
    p.contacts.swap(contacts); return events;
}
bool PhysicsWorld::contains(ecs::Entity entity) const { return impl_ && (impl_->bodies.count(entity) || impl_->characters.count(entity)); }
std::optional<MovementSample> PhysicsWorld::movement(ecs::Entity entity) const {
    if (!impl_) return {};
    const auto found=impl_->characters.find(entity);
    if (found == impl_->characters.end() || !found->second.settings.inertialMovement || !found->second.history.tick) return {};
    return found->second.history;
}
bool PhysicsWorld::grounded(ecs::Entity entity) const {
    if (!impl_) return false;
    const auto found = impl_->characters.find(entity);
    return found != impl_->characters.end() && found->second.value->GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;
}
std::optional<RayHit> PhysicsWorld::raycast(const std::array<float, 3>& origin, const std::array<float, 3>& displacement) const {
    if (!impl_) return {};
    JPH::RayCastResult result;
    if (!impl_->system.GetNarrowPhaseQuery().CastRay(JPH::RRayCast(JPH::RVec3(vec(origin)), vec(displacement)), result)) return {};
    return RayHit{static_cast<ecs::Entity>(impl_->system.GetBodyInterface().GetUserData(result.mBodyID)), result.mFraction};
}
std::optional<StaticSurfaceHit> PhysicsWorld::staticSurfaceCrossing(
    const std::array<float,3>& origin, const std::array<float,3>& displacement,
    float minimumNormalY, float maximumNormalY, SweepTriangleFaces triangleFaces) const {
    if (!impl_) return {};
    const struct StaticObjects final : JPH::BodyFilter {
        bool ShouldCollideLocked(const JPH::Body& body) const override {
            return !body.IsSensor() && body.GetMotionType()==JPH::EMotionType::Static;
        }
    } filter;
    const JPH::RRayCast ray(JPH::RVec3(vec(origin)),vec(displacement));
    JPH::RayCastSettings settings;
    settings.mTreatConvexAsSolid = false;
    if (triangleFaces == SweepTriangleFaces::Both)
        settings.SetBackFaceMode(JPH::EBackFaceMode::CollideWithBackFaces);
    JPH::AllHitCollisionCollector<JPH::CastRayCollector> hits;
    impl_->system.GetNarrowPhaseQuery().CastRay(ray,settings,hits,{},{},filter);
    hits.Sort();
    for (const auto& hit : hits.mHits) {
        const JPH::BodyLockRead lock(impl_->system.GetBodyLockInterface(),hit.mBodyID);
        if (!lock.Succeeded()) continue;
        const auto position = ray.GetPointOnRay(hit.mFraction);
        const auto& body = lock.GetBody();
        const auto normal = body.GetWorldSpaceSurfaceNormal(hit.mSubShapeID2,position);
        if (normal.GetY() >= minimumNormalY && normal.GetY() <= maximumNormalY)
            return StaticSurfaceHit{static_cast<ecs::Entity>(body.GetUserData()),
                {static_cast<float>(position.GetX()),static_cast<float>(position.GetY()),static_cast<float>(position.GetZ())},
                array(normal)};
    }
    return {};
}
std::optional<StaticSurfaceHit> PhysicsWorld::staticSurfaceCrossingEdges(
    const std::vector<std::array<float,3>>& vertices,
    const std::vector<std::array<std::size_t,2>>& edges,
    float minY, float maxY, float minimumNormalY, float maximumNormalY,
    SweepTriangleFaces triangleFaces) const {
    if (!impl_) return {};
    if (vertices.empty() || edges.empty()) return {};
    JPH::AABox queryBounds;
    bool hasEdge = false;
    for (const auto& edge : edges) {
        const auto& a = vertices[edge[0]];
        const auto& b = vertices[edge[1]];
        if (std::min(a[1], b[1]) > maxY || std::max(a[1], b[1]) < minY) continue;
        queryBounds.Encapsulate(vec(a));
        queryBounds.Encapsulate(vec(b));
        hasEdge = true;
    }
    if (!hasEdge) return {};
    queryBounds.ExpandBy(JPH::Vec3::sReplicate(0.01F));
    JPH::AllHitCollisionCollector<JPH::CollideShapeBodyCollector> bodyCollector;
    impl_->system.GetBroadPhaseQuery().CollideAABox(queryBounds, bodyCollector);
    if (bodyCollector.mHits.empty()) return {};

    struct CandidateBody {
        JPH::BodyID id;
        ecs::Entity entity;
        JPH::TransformedShape shape;
    };
    std::vector<CandidateBody> candidates;
    candidates.reserve(bodyCollector.mHits.size());
    for (const auto bodyId : bodyCollector.mHits) {
        const JPH::BodyLockRead lock(impl_->system.GetBodyLockInterface(), bodyId);
        if (!lock.Succeeded()) continue;
        const auto& body = lock.GetBody();
        if (body.IsSensor() || body.GetMotionType() != JPH::EMotionType::Static) continue;
        candidates.push_back({bodyId, static_cast<ecs::Entity>(body.GetUserData()), body.GetTransformedShape()});
    }
    if (candidates.empty()) return {};

    JPH::RayCastSettings settings;
    settings.mTreatConvexAsSolid = false;
    if (triangleFaces == SweepTriangleFaces::Both)
        settings.SetBackFaceMode(JPH::EBackFaceMode::CollideWithBackFaces);
    JPH::AllHitCollisionCollector<JPH::CastRayCollector> hits;
    for (const auto& edge : edges) {
        const auto& a = vertices[edge[0]];
        const auto& b = vertices[edge[1]];
        if (std::min(a[1], b[1]) > maxY || std::max(a[1], b[1]) < minY) continue;
        const std::array<float,3> disp{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
        if (disp[0]*disp[0] + disp[1]*disp[1] + disp[2]*disp[2] < 1e-12F) continue;
        const JPH::RRayCast ray(JPH::RVec3(vec(a)), vec(disp));
        hits.Reset();
        for (const auto& cand : candidates) {
            cand.shape.CastRay(ray, settings, hits);
        }
        if (hits.mHits.empty()) continue;
        hits.Sort();
        for (const auto& hit : hits.mHits) {
            const auto position = ray.GetPointOnRay(hit.mFraction);
            for (const auto& cand : candidates) {
                if (cand.id != hit.mBodyID) continue;
                const auto normal = cand.shape.GetWorldSpaceSurfaceNormal(hit.mSubShapeID2, position);
                if (normal.GetY() >= minimumNormalY && normal.GetY() <= maximumNormalY) {
                    return StaticSurfaceHit{cand.entity,
                        {static_cast<float>(position.GetX()), static_cast<float>(position.GetY()), static_cast<float>(position.GetZ())},
                        array(normal)};
                }
                break;
            }
        }
    }
    return {};
}
std::optional<float> PhysicsWorld::staticFloorHeight(
    const std::array<float,3>& point, float ceilingY, float minimumNormalY) const {
    if (ceilingY <= point[1]) return {};
    if (const auto hit = staticSurfaceCrossing({point[0],ceilingY,point[2]}, {0,point[1]-ceilingY,0},
            minimumNormalY,std::numeric_limits<float>::infinity()))
        return hit->position[1];
    return {};
}
std::array<float,3> PhysicsWorld::velocity(ecs::Entity entity) const {
    if (!impl_) return {};
    const auto found=impl_->characters.find(entity);
    return found==impl_->characters.end()?std::array<float,3>{}:array(found->second.value->GetLinearVelocity());
}
std::array<float,3> PhysicsWorld::actualVelocity(ecs::Entity entity) const {
    if (!impl_) return {};
    const auto found=impl_->characters.find(entity);
    return found==impl_->characters.end()?std::array<float,3>{}:found->second.actualVelocity;
}
std::array<float,3> PhysicsWorld::groundVelocity(ecs::Entity entity) const {
    if (!impl_) return {};
    const auto found=impl_->characters.find(entity);
    return found==impl_->characters.end()||!grounded(entity)?std::array<float,3>{}:array(found->second.value->GetGroundVelocity());
}
std::optional<RayHit> PhysicsWorld::sphereSweep(const std::array<float,3>& origin,
    const std::array<float,3>& displacement, float radius, ecs::Entity ignore, SweepTriangleFaces triangleFaces) const {
    if (!std::isfinite(radius)||radius<=0) throw std::invalid_argument("Sphere radius must be positive");
    if (!impl_) return {};
    struct Filter final : JPH::BodyFilter {
        ecs::Entity ignored;
        explicit Filter(ecs::Entity value):ignored(value){}
        bool ShouldCollideLocked(const JPH::Body& body) const override {
            return !body.IsSensor() && body.GetUserData()!=ignored;
        }
    } filter(ignore);
    JPH::RefConst<JPH::Shape> sphere;
    if (impl_->cachedSphereShape.GetPtr() && impl_->cachedSphereRadius == radius) {
        sphere = impl_->cachedSphereShape;
    } else {
        sphere = new JPH::SphereShape(radius);
        impl_->cachedSphereRadius = radius;
        impl_->cachedSphereShape = sphere;
    }
    JPH::ShapeCastSettings settings;
    if (triangleFaces == SweepTriangleFaces::Both)
        settings.mBackFaceModeTriangles = JPH::EBackFaceMode::CollideWithBackFaces;
    JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> hits;
    impl_->system.GetNarrowPhaseQuery().CastShape(JPH::RShapeCast(sphere,JPH::Vec3::sReplicate(1),
        JPH::RMat44::sTranslation(JPH::RVec3(vec(origin))),vec(displacement)), settings, JPH::RVec3::sZero(), hits, {}, {}, filter);
    if(!hits.HadHit()) return {};
    return RayHit{static_cast<ecs::Entity>(impl_->system.GetBodyInterface().GetUserData(hits.mHit.mBodyID2)), hits.mHit.mFraction};
}
} // namespace azurerender
