#include "render/DynamicIrradiance.hpp"
#include <limits>

namespace azurerender {
namespace {
using namespace internal;
using Sphere=DynamicIrradiance::Sphere;

Vector3 product(const Vector3& a,const Vector3& b) {
    return {a[0]*b[0],a[1]*b[1],a[2]*b[2]};
}

float visibility(const Vector3& start, const Vector3& end, const std::vector<Sphere>& blockers,
                 unsigned candidates=~0U) {
    if (blockers.empty()) return 1;
    const auto ray=subtract(end,start);
    const float length2=dot(ray,ray);
    if (length2<=1e-10F) return 1;
    float result=1;
    for (std::size_t i=0;i<blockers.size();++i) {
        if (!(candidates & (1U<<i))) continue;
        const auto& sphere=blockers[i];
        const auto offset=subtract(sphere.center,start);
        const float t=std::clamp(dot(offset,ray)/length2,0.F,1.F);
        const auto gap=subtract(offset,scaleVector(ray,t));
        const float distance2=dot(gap,gap);
        const float fraction=std::min(1.F,distance2/(sphere.radius*sphere.radius));
        result*=1-sphere.opacity*(1-fraction*fraction);
    }
    return result;
}

// Same range and attenuation semantics as localLightDistanceWeight in the material shader.
float falloff(const scene::SceneLightDesc& light,float squared) {
    const float r=std::max(.001F,light.radius);
    const float s=squared/(r*r);
    if (s>=1) return 0;
    const float window=1-s*s;
    switch (light.shape.falloff) {
    case LightFalloff::InverseSquare:
        return window*window/std::max(squared,6.103515625e-5F);
    case LightFalloff::SmoothInverseSquare:
        return window*window/(squared+1);
    case LightFalloff::RangePower:
        return std::pow(1-s,light.shape.falloffExponent);
    default:
        const float fade=1-std::sqrt(s);
        return fade*fade/(1+squared*.12F);
    }
}
} // namespace

DynamicIrradiance::DynamicIrradiance(const DynamicIrradianceSettings& settings): settings_(settings) {
    using namespace internal;
    settings_.validate();
    const auto count=static_cast<std::uint32_t>(settings_.patches.size());
    lightRays_.resize(count*cachedLights);
    previousOutgoing_.resize(count);
    previousOccluders_.reserve(8);
    current_.resize(count);
    next_.resize(count);
    outgoing_.resize(count);
    for (const auto& p:settings_.patches) {
        const auto axis=cross(p.u,p.v);
        planes_.push_back({p.center,normalize(axis),scaleVector(p.u,1/dot(p.u,p.u)),
                           scaleVector(p.v,1/dot(p.v,p.v)),4*vectorLength(axis)});
    }
    if (settings_.bounces>1) {
        for (std::uint32_t i=0;i<count;++i) {
            const auto& receiver=planes_[i];
            float sum=0;
            const auto first=betweenPatches_.size();
            for (std::uint32_t j=0;j<count;++j) {
                if (i==j) continue;
                Vec dir{};
                const float coeff=transfer(receiver.center,j,dir);
                const float factor=coeff*std::max(0.F,dot(receiver.normal,dir));
                if (factor<=0) continue;
                betweenPatches_.push_back({j,i,dir,factor});
                sum+=factor;
            }
            // Keep the discrete quadrature passive at perpendicular corners.
            if (sum>1) for (auto k=first;k<betweenPatches_.size();++k) betweenPatches_[k].weight/=sum;
        }
    }
    const auto& size=settings_.dimensions;
    centers_.reserve(settings_.cellCount());
    for (std::uint32_t z=0;z<size[2];++z)
        for (std::uint32_t y=0;y<size[1];++y)
            for (std::uint32_t x=0;x<size[0];++x) {
                const auto p=addVectors(settings_.origin,scaleVector({float(x),float(y),float(z)},settings_.spacing));
                const auto index=static_cast<std::uint32_t>(centers_.size());
                centers_.push_back(p);
                for (std::uint32_t j=0;j<count;++j) {
                    Vec dir{};
                    const float weight=transfer(p,j,dir);
                    if (weight>0) toGrid_.push_back({j,index,dir,weight});
                }
            }
    fresh_.resize(3*centers_.size());
    // Three RGB first-order cosine expansions per grid point. Keeping dimensions and
    // origin at the tail makes the prefix independent of the baked field encoding.
    rows_.resize(fresh_.size()+2);
    const auto& p=settings_.origin;
    rows_[fresh_.size()]={p[0],p[1],p[2],settings_.spacing};
    rows_.back()={float(size[0]),float(size[1]),float(size[2]),settings_.intensity};
}

bool DynamicIrradiance::blocked(const Vec& origin, const Vec& ray) const {
    using namespace internal;
    for (const auto& p:planes_) {
        const float denom=dot(p.normal,ray);
        if (std::abs(denom)<1e-7F) continue;
        const auto offset=subtract(origin,p.center);
        const float t=-dot(offset,p.normal)/denom;
        if (t<=0 || t>=1) continue;
        const auto crossing=addVectors(offset,scaleVector(ray,t));
        if (std::abs(dot(crossing,p.inverseU))<=1 && std::abs(dot(crossing,p.inverseV))<=1) return true;
    }
    return false;
}

float DynamicIrradiance::transfer(const Vec& position, std::uint32_t from, Vec& incoming) const {
    using namespace internal;
    const auto& patch=planes_[from];
    const auto ray=subtract(patch.center,position);
    const float length2=dot(ray,ray);
    if (length2<=1e-8F) return 0;
    incoming=scaleVector(ray,1/std::sqrt(length2));
    const float cosine=-dot(incoming,patch.normal);
    if (cosine<=0 || blocked(position,scaleVector(ray,.99999F))) return 0;
    return cosine*patch.area/(3.14159265F*length2+patch.area);
}

bool DynamicIrradiance::lightBlocked(std::size_t emitter,std::size_t light,const Vec& ray) {
    const auto& center=planes_[emitter].center;
    if (light>=cachedLights) return blocked(center,ray);
    // Patch geometry is immutable. The full displacement also distinguishes
    // lights along the same line on opposite sides of a static blocker.
    auto& entry=lightRays_[emitter*cachedLights+light];
    if (entry.direction!=ray) {
        entry.direction=ray;
        entry.blocked=blocked(center,ray);
    }
    return entry.blocked;
}

DynamicIrradiance::Vec DynamicIrradiance::direct(std::size_t emitter,
        const std::vector<scene::SceneLightDesc>& lights,const std::vector<Sphere>& occluders) {
    using namespace internal;
    const auto& p=planes_[emitter];
    Vec incident{};
    for (std::size_t i=0;i<lights.size();++i) {
        const auto& light=lights[i];
        if (!light.enabled || !light.shape.receivers.surfaces || light.intensity<=0) continue;
        const bool directional=light.shape.type==LightKind::Directional;
        const auto ray=directional ? scaleVector(light.shape.direction,-500000.F) : subtract(light.position,p.center);
        const float squared=dot(ray,ray);
        if (squared<=1e-8F) continue;
        const auto incoming=scaleVector(ray,1/std::sqrt(squared));
        const float cosine=dot(p.normal,incoming);
        if (cosine<=0) continue;
        float factor=directional ? 1.F : falloff(light,squared)*light.shape.angularWeight(scaleVector(incoming,-1.F));
        factor*=light.shape.influenceBox.weight(p.center);
        if (factor<=0 || lightBlocked(emitter,i,ray)) continue;
        factor*=visibility(p.center,addVectors(p.center,ray),occluders);
        incident=addVectors(incident,scaleVector(light.color,light.intensity*cosine*factor));
    }
    return incident;
}

void DynamicIrradiance::update(const std::vector<scene::SceneLightDesc>& lights,const std::vector<Sphere>& occluders,
                               double deltaSeconds,bool resetHistory) {
    using namespace internal;
    if (!(deltaSeconds>=0 && std::isfinite(deltaSeconds)) || occluders.size()>8)
        throw std::invalid_argument("Invalid dynamic irradiance frame");
    for (const auto& blocker:occluders)
        if (!(blocker.opacity>=0 && blocker.opacity<=1 && blocker.radius>0 && std::isfinite(blocker.radius)
              && std::isfinite(dot(blocker.center,blocker.center))))
            throw std::invalid_argument("Invalid irradiance blocker");
    for (std::size_t i=0;i<planes_.size();++i) {
        const auto& p=settings_.patches[i];
        current_[i]=addVectors(p.emission,product(p.albedo,direct(i,lights,occluders)));
        outgoing_[i]=current_[i];
    }
    for (unsigned bounce=1;bounce<settings_.bounces;++bounce) {
        std::fill(next_.begin(),next_.end(),Vec{});
        for (const auto& link:betweenPatches_) {
            const auto i=link.receiver, j=link.emitter;
            const float v=visibility(planes_[j].center,planes_[i].center,occluders);
            next_[i]=addVectors(next_[i],scaleVector(current_[j],link.weight*v));
        }
        for (std::size_t i=0;i<planes_.size();++i) {
            current_[i]=product(settings_.patches[i].albedo,next_[i]);
            outgoing_[i]=addVectors(outgoing_[i],current_[i]);
        }
    }

    // Only the target is reusable. Even an unchanged target must advance
    // the temporal response and honour history resets on every update.
    const auto equal=[](const Sphere& a,const Sphere& b) {
        return a.center==b.center && a.radius==b.radius && a.opacity==b.opacity;
    };
    if (!initialized_ || outgoing_!=previousOutgoing_ ||
        !std::equal(occluders.begin(),occluders.end(),previousOccluders_.begin(),previousOccluders_.end(),equal)) {
        sampleReceivers(occluders);
        previousOutgoing_=outgoing_;
        previousOccluders_=occluders;
    }
    const float blend=(!initialized_ || resetHistory || settings_.responseSeconds==0)
        ? 1.F : static_cast<float>(-std::expm1(-deltaSeconds/settings_.responseSeconds));
    for (std::size_t i=0;i<fresh_.size();++i)
        for (unsigned k=0;k<4;++k) {
            const float value=fresh_[i][k];
            if (!std::isfinite(value)) throw std::invalid_argument("Non-finite dynamic irradiance");
            auto& out=rows_[i][k];
            out=blend==1.F ? value : out+(value-out)*blend;
        }
    initialized_=true;
}

void DynamicIrradiance::sampleReceivers(const std::vector<Sphere>& occluders) {
    using namespace internal;
    // Reject links outside each blocker's tangent cone. Only surviving
    // blockers use the exact segment distance, in their original order.
    struct Cone { Vec offset; float threshold; };
    std::array<std::array<Cone,8>,128> cones;
    const auto count=occluders.size();
    const bool cull=count && planes_.size()<=cones.size() && count<=cones[0].size();
    if (cull) {
        for (std::size_t i=0;i<planes_.size();++i) {
            for (std::size_t j=0;j<count;++j) {
                const auto& sphere=occluders[j];
                const auto delta=subtract(sphere.center,planes_[i].center);
                // The incoming direction points towards the emitter. Widen
                // the tangent cone for normalization and projection error.
                constexpr float margin=192.F*std::numeric_limits<float>::epsilon();
                const float r2=sphere.radius*sphere.radius;
                const float cutoff=(1.F-margin)*dot(delta,delta)-r2;
                const bool finite=r2>=std::numeric_limits<float>::min() && std::isfinite(cutoff);
                cones[i][j]={delta,finite && cutoff>0 ? -std::sqrt(cutoff) : 0.F};
            }
        }
    }
    const auto transmission=[&](const Link& link) {
        if (!count) return 1.F;
        unsigned candidates=~0U;
        if (cull) {
            candidates=0U;
            const auto& row=cones[link.emitter];
            for (std::size_t j=0;j<count;++j) {
                const auto& cone=row[j];
                if (!(cone.threshold<0 && dot(cone.offset,link.incoming)>cone.threshold))
                    candidates|=1U<<j;
            }
            if (!candidates) return 1.F;
        }
        return visibility(planes_[link.emitter].center,centers_[link.receiver],occluders,candidates);
    };
    // Each patch emits into a probe at most once. Adjacent links
    // target the same receiver, so an empty receiver stays black.
    auto it=toGrid_.begin();
    for (std::size_t i=0;i<centers_.size();++i) {
        Row red{},green{},blue{};
        while (it!=toGrid_.end() && it->receiver==i) {
            const auto j=it->emitter;
            const float factor=it->weight*transmission(*it);
            const auto& v=it->incoming;
            const auto accumulate=[&](Row& row,float energy) {
                const float half=.5F*energy;
                row[0]+=half*v[0];
                row[1]+=half*v[1];
                row[2]+=half*v[2];
                row[3]+=.25F*energy;
            };
            const auto& light=outgoing_[j];
            accumulate(red,light[0]*factor);
            accumulate(green,light[1]*factor);
            accumulate(blue,light[2]*factor);
            ++it;
        }
        fresh_[3*i]=red;
        fresh_[3*i+1]=green;
        fresh_[3*i+2]=blue;
    }
}

} // namespace azurerender
