#pragma once

#include "assets/GltfLoader.hpp"
#include "scene/ParticleSampling.hpp"
#include "scene/TransformEditing.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <stdexcept>

namespace azurerender {

namespace particle_pose {
inline const AnimationCurve* displacement(const LoadedAsset& mesh, int index) {
    if (index < 0) return nullptr;
    const auto& clip = mesh.animations.at(std::size_t(index));
    if (clip.channels.size() != 1 || clip.channels[0].path != AssetAnimationPath::Translation)
        throw std::invalid_argument("Particle displacement needs one translation channel");
    const auto& curve = clip.samplers.at(clip.channels[0].samplerIndex).curve;
    if (curve.width != 3 || curve.rotation || curve.interpolation != CurveInterpolation::Linear ||
        curve.times.size() < 2 || curve.times.size() > 1025 || curve.times.front() != 0.F || curve.times.back() != 1.F)
        throw std::invalid_argument("Particle displacement needs a normalized linear curve");
    validateCurve(curve);
    return &curve;
}

inline void displace(internal::Vector3& position, const AnimationCurve& curve, float f) {
    const auto next = std::upper_bound(curve.times.begin(), curve.times.end(), f);
    const auto i = std::min(std::size_t(next - curve.times.begin()), curve.times.size() - 1);
    const float t = (f - curve.times[i-1]) / (curve.times[i] - curve.times[i-1]);
    for (unsigned k = 0; k < 3; ++k)
        position[k] += (1.F - t) * curve.values[(i-1)*3+k] + t * curve.values[i*3+k];
}

// Reconstruct the parent at the instant of emission, not at the current time.
// Children stay at their launch point when their parent moves away.
struct Spawn {
    scene::particles::Birth birth;
    internal::Vector3 origin{};
    float size = 1.F;
};

inline std::optional<Spawn> spawn(const scene::ParticleEmitter& e, const scene::ParticleEmitter* source,
                                  double time, unsigned slot, unsigned capacity, unsigned tier,
                                  const scene::particles::Accelerations* sourceForces = nullptr) {
    namespace p = scene::particles;
    if (e.birthSource.empty()) {
        if (auto b = p::birth(e, time, slot, capacity, tier)) return Spawn{*b};
        return {};
    }
    if (!source) return {};
    const unsigned children = capacity / unsigned(e.sourceSlots);
    auto parent = p::birth(*source, time, slot / children, e.sourceSlots, tier);
    if (!parent) return {};
    auto child = p::birth(e, parent->age, slot % children, children, tier);
    if (!child) return {};
    parent->age = std::max(0., parent->age - child->age / e.speed);
    const auto launch = sourceForces ? p::evaluate(*source, *parent, {0,0,0,1}, *sourceForces)
                                     : p::evaluate(*source, *parent, {0,0,0,1});
    child->serial += 2654435761U * parent->serial;
    return Spawn{*child, launch.translation, e.inheritSize ? launch.scale[0] : 1.F};
}
} // namespace particle_pose

inline void sampleParticlePose(const scene::ParticleEmitter& emitter, const LoadedAsset& mesh,
                               AssetPose& pose, double seconds, unsigned tier,
                               const internal::Matrix4& model, const internal::Vector3& eyeDirection,
                               const internal::Vector3& up, const scene::ParticleEmitter* source = nullptr) {
    namespace particles = scene::particles;
    const auto roots = mesh.jointNodes.size();
    if (!mesh.hasSkin || roots == 0 || roots > 4096 || roots != mesh.nodes.size() ||
        emitter.atlasFrames <= 0 || roots % emitter.atlasFrames != 0)
        throw std::invalid_argument("Particle emitter requires a bounded rigid node pool");
    const auto frames = unsigned(emitter.atlasFrames);
    const auto capacity = unsigned(roots / frames);
    if (emitter.sourceSlots <= 0 || capacity % unsigned(emitter.sourceSlots) ||
        (emitter.rate == 0.F && capacity < std::size_t(emitter.cycles) * emitter.count * emitter.launches) ||
        (source && (!source->birthSource.empty() || source->displacementClip >= 0 ||
                    source->clockNode != emitter.clockNode || source->rate <= 0.F || emitter.speed <= 0.F)))
        throw std::invalid_argument("Incompatible particle pool or birth source");
    const auto* track = particle_pose::displacement(mesh, emitter.displacementClip);
    // Birth sources share the child model basis. Transform world forces
    // once per pool, including non-uniform scale but excluding translation.
    const bool needsInverse = emitter.billboard || emitter.worldAcceleration || (source && source->worldAcceleration);
    const auto inverse = needsInverse ? scene::inverseAffine(model) : scene::identityMatrix();
    const auto forces = particles::localAccelerations(emitter, inverse);
    const auto parentForces = source ? particles::localAccelerations(*source, inverse) : particles::Accelerations{};
    auto billboard = particles::Quat{0,0,0,1};
    if (emitter.billboard) {
        const auto front = emitter.upright ? internal::Vector3{eyeDirection[0],0,eyeDirection[2]} : eyeDirection;
        billboard = particles::facing(inverse, front, emitter.upright ? internal::Vector3{0,1,0} : up);
    }
    for (unsigned slot = 0; slot < capacity; ++slot) {
        const auto birth = particle_pose::spawn(emitter, source, seconds, slot, capacity, tier, &parentForces);
        const unsigned frame = birth ? particles::atlasFrame(emitter, birth->birth) : frames;
        for (unsigned i = 0; i < frames; ++i) {
            const auto root = slot * frames + i;
            const auto node = mesh.jointNodes[root];
            if (node != root || mesh.nodes[node].parent >= 0 || mesh.nodes[node].usesMatrix)
                throw std::invalid_argument("Particle pool slots must be independent TRS roots in node order");
            if (i != frame) pose.local.at(node).opacity = 0.F;
        }
        if (!birth) continue;
        auto& local = pose.local.at(slot * frames + frame);
        auto sample = particles::evaluate(emitter, birth->birth, billboard, forces);
        if (track) particle_pose::displace(sample.translation, *track, float(birth->birth.age / birth->birth.lifetime));
        for (unsigned i = 0; i < 3; ++i) {
            local.translation[i] += birth->origin[i] + sample.translation[i];
            local.scale[i] *= sample.scale[i] * birth->size;
        }
        local.rotation = quaternionProduct(sample.rotation, local.rotation);
        local.opacity *= sample.opacity;
    }
    resolveAssetPose(mesh, pose);
}
} // namespace azurerender
