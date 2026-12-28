#pragma once

#include "assets/GltfLoader.hpp"
#include "scene/ParticleSampling.hpp"
#include "scene/TransformEditing.hpp"

namespace azurerender {

inline void sampleParticlePose(const scene::ParticleEmitter& emitter, const LoadedAsset& mesh,
                               AssetPose& pose, double seconds, unsigned tier,
                               const internal::Matrix4& model, const internal::Vector3& eyeDirection,
                               const internal::Vector3& up) {
    namespace particles = scene::particles;
    const auto capacity = mesh.jointNodes.size();
    if (!mesh.hasSkin || capacity == 0 || capacity > 4096 || capacity != mesh.nodes.size() ||
        (emitter.rate == 0.F && capacity < std::size_t(emitter.cycles) * emitter.count * emitter.launches))
        throw std::invalid_argument("Particle emitter requires a bounded rigid node pool");
    const auto billboard = emitter.billboard ? particles::facing(scene::inverseAffine(model), eyeDirection, up)
                                             : particles::Quat{0,0,0,1};
    for (unsigned slot = 0; slot < capacity; ++slot) {
        const auto node = mesh.jointNodes[slot];
        if (node != slot || mesh.nodes[node].parent >= 0 || mesh.nodes[node].usesMatrix)
            throw std::invalid_argument("Particle pool slots must be independent TRS roots in node order");
        auto& local = pose.local.at(node);
        const auto b = particles::birth(emitter, seconds, slot, static_cast<unsigned>(capacity), tier);
        if (!b) {
            local.opacity = 0.F;
            continue;
        }
        const auto sample = particles::evaluate(emitter, *b, billboard);
        for (unsigned i = 0; i < 3; ++i) {
            local.translation[i] += sample.translation[i];
            local.scale[i] *= sample.scale[i];
        }
        local.rotation = quaternionProduct(sample.rotation, local.rotation);
        local.opacity *= sample.opacity;
    }
    resolveAssetPose(mesh, pose);
}
} // namespace azurerender
