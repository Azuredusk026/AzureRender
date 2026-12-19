#pragma once

#include "render/LinearMath.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace azurerender {

// World-space, Lambertian transport patches. Tangents are half edges, in metres.
// Receiving face follows cross(u,v). Either face blocks a transport segment.
struct DiffusePatch {
    internal::Vector3 center{};
    internal::Vector3 u{}, v{};
    internal::Vector3 albedo{.5F,.5F,.5F};
    internal::Vector3 emission{};
};

struct IrradianceOccluder {
    std::string node;
    internal::Vector3 offset{};
    float radius=.5F;
    float opacity=1;
};

struct DynamicIrradianceSettings {
    internal::Vector3 origin{};
    float spacing=1;
    std::array<std::uint32_t,3> dimensions{2,2,2};
    float intensity=1;
    float responseSeconds=.08F;
    std::uint32_t bounces=1;
    std::vector<DiffusePatch> patches;
    std::vector<IrradianceOccluder> occluders;

    std::size_t cellCount() const noexcept {
        return static_cast<std::size_t>(dimensions[0])*dimensions[1]*dimensions[2];
    }

    void validate() const {
        using namespace internal;
        const auto finite=[](const Vector3& p, float bound) {
            return std::all_of(p.begin(),p.end(),[&](float x){return std::abs(x)<=bound;});
        };
        if (!finite(origin,100000.F) || !(spacing>=.05F && spacing<=100.F) ||
            !(intensity>=0 && intensity<=16) || !(responseSeconds>=0 && responseSeconds<=10) ||
            bounces<1 || bounces>3 || patches.empty() || patches.size()>128 || occluders.size()>8)
            throw std::invalid_argument("Invalid dynamic irradiance configuration");
        for (auto n:dimensions)
            if (n<2 || n>64) throw std::invalid_argument("Invalid dynamic irradiance dimension");
        if (cellCount()>16384 || cellCount()*patches.size()>262144 ||
            cellCount()*patches.size()*patches.size()>8388608)
            throw std::invalid_argument("Dynamic irradiance transport budget exceeded");
        for (const auto& patch:patches) {
            const float a=vectorLength(patch.u), b=vectorLength(patch.v);
            if (!finite(patch.center,100000.F) || !(a>=.005F && a<=1000.F && b>=.005F && b<=1000.F)
                || std::abs(dot(patch.u,patch.v))>1e-4F*a*b)
                throw std::invalid_argument("Expected orthogonal diffuse patch half edges");
            for (unsigned c=0;c<3;++c)
                if (!(patch.albedo[c]>=0 && patch.albedo[c]<=1 &&
                      patch.emission[c]>=0 && patch.emission[c]<=65504.F))
                    throw std::invalid_argument("Invalid diffuse patch reflectance or emission");
        }
        for (const auto& o:occluders)
            if (o.node.empty() || !finite(o.offset,10000.F) || !(o.radius>=.01F && o.radius<=100.F) ||
                !(o.opacity>=0 && o.opacity<=1))
                throw std::invalid_argument("Invalid dynamic irradiance occluder");
    }
};

} // namespace azurerender
