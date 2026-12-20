#pragma once

#include "render/PrimitiveOpacity.hpp"
#include "scene/Frustum.hpp"
#include "scene/PlanarReflector.hpp"
#include "scene/RenderComponentSet.hpp"
#include "scene/SceneDescription.hpp"
#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <unordered_map>

namespace azurerender {

// A reflected draw reads the same primitive and instance index as the main
// pass, including authored fades and the camera's target-visibility fade.
inline float planarNodeOpacity(const std::vector<std::vector<float>>& opacities,
                               std::uint32_t instance, std::uint32_t node) {
    float coverage = 1.F;
    forEachPrimitiveOpacityRun(opacities, node, instance, 1,
        [&](const PrimitiveOpacityRun& run) { coverage = run.opacity; });
    return coverage;
}

class PlanarSourceSelection {
public:
    void reset(const scene::SceneDescription& scene,std::optional<std::size_t> plane) {
        overrides_.clear();
        fallback_=false;
        if(!plane)return;
        const auto& node=scene.nodes.at(*plane);
        const auto* settings=node.renderComponents ? node.renderComponents->get<scene::PlanarReflector>() : nullptr;
        if(!settings)throw std::invalid_argument("Missing planar reflector settings");
        fallback_=!settings->markedOnly;
        for(const auto& item:scene.nodes) {
            if(!item.renderComponents)continue;
            const auto* source=item.renderComponents->get<scene::PlanarSource>();
            if(!source || source->enabled==fallback_)continue;
            if(item.id.empty() || !overrides_.emplace(item.id,source->enabled).second)
                throw std::invalid_argument("Expected unique planar source node identity");
        }
    }

    bool includes(const std::string& node) const {
        if(overrides_.empty())return fallback_;
        const auto it=overrides_.find(node);
        return it==overrides_.end() ? fallback_ : it->second;
    }
private:
    bool fallback_=false;
    std::unordered_map<std::string,bool> overrides_;
};

// Shared std140 tail. The XYZ of each aperture row is a normalized world
// tangent divided by the corresponding half-extent. W translates the origin.
struct PlanarParameters {
    std::array<float,4> equation{}, apertureX{}, apertureY{};
    std::array<float,4> surface{}; // thickness, cosine threshold, roughness, strength
    std::array<float,4> filter{};  // radius in reflection texels, clip bias, camera range, reserved
};
static_assert(sizeof(PlanarParameters)==80);

struct PlanarReflectionView {
    using Vec=internal::Vector3;
    using Mat=internal::Matrix4;
    using Plane=scene::PlanarReflector;
    Mat mirror{};
    Vec eye{};
    PlanarParameters parameters{};
    scene::FrustumPlanes reflected{}, aperture{};
    float range=0;

    static std::optional<std::size_t> select(const scene::SceneDescription& scene) {
        std::optional<std::size_t> selected;
        for(std::size_t i=0;i<scene.nodes.size();++i) {
            const auto& components=scene.nodes[i].renderComponents;
            if(!components) continue;
            const auto* plane=components->get<Plane>();
            if(!plane || !plane->enabled) continue;
            if(selected) throw std::invalid_argument("Only one active reflection plane per view is supported");
            selected=i;
        }
        return selected;
    }

    static void validate(const Plane& p) {
        if (!(p.width>=.01F && p.width<=2000 && p.height>=.01F && p.height<=2000 &&
              p.resolutionScale>=.125F && p.resolutionScale<=1 && p.clipBias>=0 && p.clipBias<=1 &&
              p.receiverThickness>=.001F && p.receiverThickness<=1 &&
              p.normalThreshold>=.1F && p.normalThreshold<=1 && p.maxRoughness>=.01F && p.maxRoughness<=1 &&
              p.strength>=0 && p.strength<=1 && p.filterRadius>=0 && p.filterRadius<=12 &&
              p.maxDistance>=.1F && p.maxDistance<=1000))
            throw std::invalid_argument("Invalid planar reflector");
    }

    static std::optional<PlanarReflectionView> make(const Plane& p,const Mat& world,
                                                     const Vec& camera,const Mat& viewProjection) {
        using namespace internal;
        validate(p);
        if(!p.enabled || p.strength==0) return {};
        const Vec x{world[0],world[1],world[2]},y{world[4],world[5],world[6]},z{world[8],world[9],world[10]};
        const Vec origin{world[12],world[13],world[14]};
        const float xs=vectorLength(x),ys=vectorLength(y);
        const float halfX=xs*p.width*.5F, halfY=ys*p.height*.5F;
        if(!(halfX>1e-5F && halfY>1e-5F && std::isfinite(halfX+halfY) &&
             std::abs(dot(x,y))<=1e-4F*xs*ys && std::abs(dot(cross(x,y),z))>1e-8F))
            throw std::invalid_argument("Degenerate or sheared planar transform");
        Vec n=normalize(cross(x,y));
        if(dot(n,z)<0) n=scaleVector(n,-1.F);
        const float d=-dot(n,origin);
        const float height=dot(n,camera)+d;
        if(!std::isfinite(height)) throw std::invalid_argument("Invalid planar view");
        if(height<=p.clipBias || height>=p.maxDistance) return {};

        PlanarReflectionView out;
        out.range=p.maxDistance;
        out.mirror=scene::identityMatrix();
        for(unsigned i=0;i<3;++i) {
            for(unsigned j=0;j<3;++j) out.mirror[4*j+i]-=2*n[i]*n[j];
            out.mirror[12+i]=-2*d*n[i];
        }
        out.eye=transformPosition(out.mirror,camera);
        out.reflected=scene::extractFrustumPlanes(multiply(viewProjection,out.mirror));
        const auto row=[&](const Vec& v,float length) {
            const auto axis=scaleVector(normalize(v),1/length);
            return std::array<float,4>{axis[0],axis[1],axis[2],-dot(origin,axis)};
        };
        out.parameters={{n[0],n[1],n[2],d},row(x,halfX),row(y,halfY),
                        {p.receiverThickness,p.normalThreshold,p.maxRoughness,p.strength},
                        {p.filterRadius,p.clipBias,p.maxDistance,0}};
        // The reflected eye sees the world through the finite rectangle.
        // Cull only entire boxes. Per-fragment clipping handles crossing geometry.
        const auto u=scaleVector(x,.5F*p.width),v=scaleVector(y,.5F*p.height);
        const Vec corners[]={subtract(subtract(origin,u),v),subtract(addVectors(origin,u),v),
                             addVectors(addVectors(origin,u),v),addVectors(subtract(origin,u),v)};
        for(unsigned i=0;i<4;++i) {
            const auto a=subtract(corners[i],out.eye),b=subtract(corners[(i+1)%4],out.eye);
            Vec normal=normalize(cross(a,b));
            if(dot(normal,subtract(origin,out.eye))<0) normal=scaleVector(normal,-1);
            out.aperture.planes[i]={normal[0],normal[1],normal[2],-dot(normal,out.eye)};
        }
        out.aperture.planes[4]={n[0],n[1],n[2],d-p.clipBias};
        out.aperture.planes[5]={-n[0],-n[1],-n[2],p.maxDistance-d};
        return out;
    }

    bool accepts(const Vec& minimum,const Vec& maximum) const {
        float distance2=0;
        for(unsigned i=0;i<3;++i) {
            const auto delta=std::clamp(eye[i],minimum[i],maximum[i])-eye[i];
            distance2+=delta*delta;
        }
        return distance2<=range*range && scene::boundsInsideFrustum(reflected,minimum,maximum)
            && scene::boundsInsideFrustum(aperture,minimum,maximum);
    }
};
} // namespace azurerender
