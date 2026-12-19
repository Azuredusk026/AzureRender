#pragma once

#include "render/DynamicIrradianceSettings.hpp"
#include "scene/SceneDescription.hpp"
#include <array>
#include <vector>

namespace azurerender {

// Static visibility and form factors belong to the scene. Incident flux, moving
// occlusion and response history belong to the renderer, never to a frame slot.
class DynamicIrradiance final {
public:
    using Row=std::array<float,4>;
    using Vec=internal::Vector3;
    struct Sphere { Vec center; float radius, opacity; };
    explicit DynamicIrradiance(const DynamicIrradianceSettings& settings);
    void update(const std::vector<scene::SceneLightDesc>& lights, const std::vector<Sphere>& occluders,
                double deltaSeconds, bool resetHistory=false);
    const std::vector<Row>& rows() const noexcept { return rows_; }
    std::size_t transportLinks() const noexcept { return toGrid_.size(); }

private:
    struct Plane {
        Vec center, normal, inverseU, inverseV;
        float area;
    };
    struct Link {
        std::uint32_t emitter, receiver;
        Vec incoming;
        float weight;
    };
    bool blocked(const Vec& origin, const Vec& ray) const;
    float transfer(const Vec& position, std::uint32_t from, Vec& incoming) const;
    Vec direct(const Plane&,const std::vector<scene::SceneLightDesc>&,const std::vector<Sphere>&) const;

    DynamicIrradianceSettings settings_;
    std::vector<Plane> planes_;
    std::vector<Link> toGrid_, betweenPatches_;
    std::vector<Vec> centers_, outgoing_, current_, next_;
    std::vector<Row> rows_, fresh_;
    bool initialized_=false;
};

} // namespace azurerender
