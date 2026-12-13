#pragma once

#include "assets/AssetDeformation.hpp"
#include "animation/FootPlant.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace azurerender {
struct BoundFootSole {
    std::vector<std::size_t> shoe;
    std::vector<std::size_t> sole;
    float forwardMidpoint = 0;
};

inline BoundFootSole bindFootSole(const LoadedAsset& asset, const AssetPose& bind,
    std::size_t ankle, std::optional<std::size_t> toe, float minimumWeight, float soleBand) {
    BoundFootSole result;
    std::vector<float> heights;
    float bottom = std::numeric_limits<float>::infinity();
    float near = bottom, far = -bottom;
    for (std::size_t i=0; i<asset.vertices.size(); ++i) {
        const auto& vertex = asset.vertices[i];
        float weight = 0;
        for (std::size_t influence=0; influence<vertex.weights.size(); ++influence) {
            if (vertex.weights[influence] <= 0) continue;
            const auto joint = asset.jointNodes.at(vertex.joints[influence]);
            if (joint==ankle || (toe && joint==*toe)) weight += vertex.weights[influence];
        }
        if (weight < minimumWeight) continue;
        const auto p = deformedVertexPosition(asset,i,&bind,{});
        result.shoe.push_back(i);
        heights.push_back(p[1]);
        bottom = std::min(bottom,p[1]);
        near = std::min(near,p[2]);
        far = std::max(far,p[2]);
    }
    if (result.shoe.empty()) return result;
    result.forwardMidpoint = .5F*(near+far);
    for (std::size_t i=0; i<heights.size(); ++i)
        if (heights[i] <= bottom+soleBand) result.sole.push_back(result.shoe[i]);
    return result;
}

struct FootSolePoint {
    std::size_t index = 0;
    internal::Vector3 position{0, std::numeric_limits<float>::infinity(), 0};
};

struct BoundShoeEdges {
    std::vector<std::size_t> vertices;
    std::vector<std::array<std::size_t,2>> edges;
};

inline BoundShoeEdges bindShoeEdges(const LoadedAsset& asset, std::vector<std::size_t> shoe) {
    BoundShoeEdges result{std::move(shoe),{}};
    constexpr auto absent = std::numeric_limits<std::size_t>::max();
    std::vector<std::size_t> shoeIndex(asset.vertices.size(),absent);
    for (std::size_t i=0; i<result.vertices.size(); ++i)
        shoeIndex[result.vertices[i]]=i;
    for (std::size_t i=0; i+2<asset.indices.size(); i+=3) {
        const auto a=shoeIndex[asset.indices[i]], b=shoeIndex[asset.indices[i+1]], c=shoeIndex[asset.indices[i+2]];
        if (a==absent || b==absent || c==absent) continue;
        if (a!=b) result.edges.push_back({std::min(a,b),std::max(a,b)});
        if (b!=c) result.edges.push_back({std::min(b,c),std::max(b,c)});
        if (c!=a) result.edges.push_back({std::min(c,a),std::max(c,a)});
    }
    std::sort(result.edges.begin(),result.edges.end());
    result.edges.erase(std::unique(result.edges.begin(),result.edges.end()),result.edges.end());
    return result;
}

inline FootSolePoint lowestFootSole(const LoadedAsset& asset, const AssetPose& pose,
    const internal::Matrix4& model, const std::array<float,2>& morph, const std::vector<std::size_t>& vertices) {
    FootSolePoint result;
    for (const auto index : vertices) {
        const auto position = internal::transformPosition(model,deformedVertexPosition(asset,index,&pose,morph));
        if (position[1] < result.position[1]) result = {index, position};
    }
    return result;
}

inline float supportSoleLift(float plane, float lowest, float maximumLift) {
    return std::clamp(plane-lowest,0.F,maximumLift);
}

struct SwingSoleSettings {
    float maximumLift, probeRadius, maximumGrade;
    bool stepAware = false;
    bool landingTransfer = false;
};

template<bool includeSupportRegions = false>
inline auto soleContactPatch(const LoadedAsset& asset, const AssetPose& pose,
    const internal::Matrix4& model, const std::array<float,2>& morph, const std::vector<std::size_t>& indices) {
    constexpr std::size_t primaryCount = 5;
    constexpr std::size_t regionCount = 3;
    constexpr float infinity = std::numeric_limits<float>::infinity();
    std::array<internal::Vector3,primaryCount + (includeSupportRegions ? regionCount*regionCount : 0)> samples{};
    constexpr std::array<std::array<float,2>,4> diagonals{{{1,1},{1,-1},{-1,1},{-1,-1}}};
    std::array<float,4> extreme;
    extreme.fill(-infinity);
    samples[0][1] = infinity;
    std::vector<internal::Vector3> positions;
    internal::Vector3 minimum{infinity,0,infinity}, maximum{-infinity,0,-infinity};
    if constexpr (includeSupportRegions) positions.reserve(indices.size());
    for (const auto index : indices) {
        const auto p = internal::transformPosition(model,deformedVertexPosition(asset,index,&pose,morph));
        if (p[1] < samples[0][1]) samples[0] = p;
        for (std::size_t corner=0; corner<diagonals.size(); ++corner) {
            const float extent = p[0]*diagonals[corner][0]+p[2]*diagonals[corner][1];
            auto& sample = samples[corner+1];
            if (extent > extreme[corner] || (extent==extreme[corner] && p[1]<sample[1])) {
                extreme[corner] = extent;
                sample = p;
            }
        }
        if constexpr (includeSupportRegions) {
            positions.push_back(p);
            for (const auto axis : {0,2}) {
                minimum[axis] = std::min(minimum[axis],p[axis]);
                maximum[axis] = std::max(maximum[axis],p[axis]);
            }
        }
    }
    if constexpr (includeSupportRegions) {
        // Use actual deformed vertices so the patch can detect a tread inside its perimeter.
        for (std::size_t index=primaryCount; index<samples.size(); ++index) samples[index][1] = infinity;
        const auto region = [&](float value, std::size_t axis) {
            const float span = maximum[axis]-minimum[axis];
            const float relative = span>0 ? (value-minimum[axis])/span : 0.F;
            return std::min(regionCount-1,static_cast<std::size_t>(relative*static_cast<float>(regionCount)));
        };
        for (const auto& p : positions) {
            auto& sample = samples[primaryCount + region(p[0],0) + regionCount*region(p[2],2)];
            if (p[1]<sample[1]) sample = p;
        }
        for (std::size_t index=primaryCount; index<samples.size(); ++index)
            if (samples[index][1]==infinity) samples[index] = samples[0];
    }
    return samples;
}

template<std::size_t N, class SurfaceHeight>
float solePatchDepth(const std::array<internal::Vector3,N>& points, SurfaceHeight surfaceHeight) {
    float depth = 0;
    for (auto point=points.begin(); point!=points.end(); ++point) {
        if (std::find(points.begin(),point,*point)!=point) continue;
        if (const auto floor=surfaceHeight(*point)) depth=std::max(depth,*floor-(*point)[1]);
    }
    return depth+std::min(depth,.0005F);
}

template<std::size_t N, class SurfaceHeight>
float supportPatchLift(const std::array<internal::Vector3,N>& points, float maximumLift, float priorLift,
    SurfaceHeight surfaceHeight) {
    const float remaining=std::max(0.F,maximumLift-priorLift);
    return remaining>0 ? std::min(solePatchDepth(points,surfaceHeight),remaining) : 0.F;
}

struct PlanarSoleSupport {
    internal::Vector3 center;
    foot_plant::Rotation rotation;
    float lift;
    float centerHeight;
    std::array<float,2> gradient;

    internal::Vector3 apply(const internal::Vector3& point) const {
        using namespace internal;
        const auto offset = subtract(point,center);
        const Vector3 axis{rotation[0],rotation[1],rotation[2]};
        const auto t = scaleVector(cross(axis,offset),2);
        const auto rotated = addVectors(offset,addVectors(scaleVector(t,rotation[3]),cross(axis,t)));
        auto result = addVectors(center,rotated);
        result[1] += lift;
        return result;
    }

    float heightAt(const internal::Vector3& point) const {
        return centerHeight + gradient[0]*(point[0]-center[0]) + gradient[1]*(point[2]-center[2]);
    }
};

template<std::size_t N, class SurfaceHeight, class ReferenceHeight>
bool confirmPlanarSoleSupport(const std::array<internal::Vector3,N>& points,
    SurfaceHeight surfaceHeight, ReferenceHeight referenceHeight) {
    float minimumGap = std::numeric_limits<float>::infinity();
    for (const auto& point : points) {
        const auto height = surfaceHeight(point);
        if (!height || std::abs(*height-referenceHeight(point)) > .006F) return false;
        minimumGap = std::min(minimumGap,point[1]-*height);
    }
    return minimumGap >= -.002F && minimumGap <= .01F;
}

template<std::size_t N>
std::optional<PlanarSoleSupport> fitPlanarSoleSupport(const std::array<internal::Vector3,N>& points,
    const std::array<float,N>& heights, float minimumNormalY) {
    using namespace internal;
    Vector3 center{};
    float meanHeight = 0;
    for (std::size_t i=0; i<N; ++i) {
        center = addVectors(center,scaleVector(points[i],1.F/N));
        meanHeight += heights[i]/N;
    }
    float xx=0, xz=0, zz=0, shoeX=0, shoeZ=0, floorX=0, floorZ=0;
    for (std::size_t i=0; i<N; ++i) {
        const auto p = subtract(points[i],center);
        const float h = heights[i]-meanHeight;
        xx += p[0]*p[0];
        xz += p[0]*p[2];
        zz += p[2]*p[2];
        shoeX += p[0]*p[1];
        shoeZ += p[2]*p[1];
        floorX += p[0]*h;
        floorZ += p[2]*h;
    }
    const float determinant = xx*zz-xz*xz;
    if (determinant < 1e-8F) return {};
    const auto gradient = [&](float x, float z) {
        return std::array{(zz*x-xz*z)/determinant,(xx*z-xz*x)/determinant};
    };
    const auto sole = gradient(shoeX,shoeZ), floor = gradient(floorX,floorZ);
    const auto normal = normalize(Vector3{-floor[0],1,-floor[1]});
    if (normal[1] < minimumNormalY || normal[1] > .999F) return {};
    PlanarSoleSupport result{center,foot_plant::between({-sole[0],1,-sole[1]},normal),0,meanHeight,floor};
    for (std::size_t i=0; i<N; ++i)
        if (std::abs(heights[i]-result.heightAt(points[i]))>.006F) return {};
    float depth = -std::numeric_limits<float>::infinity();
    for (const auto& point : points) {
        const auto rotated = result.apply(point);
        depth = std::max(depth,result.heightAt(rotated)-rotated[1]);
    }
    result.lift = depth+.0005F;
    return result;
}

template<std::size_t N, class SurfaceHeight>
float swingPatchLift(const std::array<internal::Vector3,N>& points, const SwingSoleSettings& settings,
    SurfaceHeight surfaceHeight) {
    return std::min(solePatchDepth(points,surfaceHeight),settings.maximumLift);
}

struct SwingLandingCorrection {
    float forward;
    float lift;
};

template<class Accept>
std::optional<internal::Vector3> plantedTangentOffset(const internal::Vector3& riserNormal,
    const internal::Vector3& supportNormal, float limit, Accept accept) {
    using namespace internal;
    const auto tangent = subtract(riserNormal,scaleVector(supportNormal,dot(riserNormal,supportNormal)));
    const float length = vectorLength(tangent);
    if (limit <= 0 || length < 1e-5F) return {};
    constexpr float increment = .0005F;
    const auto axis = scaleVector(tangent,1.F/length);
    const auto count = static_cast<int>(std::ceil(limit/increment));
    for (int step=1; step<=count; ++step) {
        const float distance = std::min(step*increment,limit);
        for (const float sign : {1.F,-1.F}) {
            const auto offset = scaleVector(axis,distance*sign);
            if (accept(offset)) return offset;
        }
    }
    return std::nullopt;
}

enum class SwingStepBlock { None, FromTread, FromPrevious };

template<std::size_t N, class FloorAt>
std::optional<float> swingStepPriorTread(const std::array<internal::Vector3,N>& patch,
    float reach, FloorAt floorAt) {
    std::optional<float> tread;
    for (const auto& point : patch) {
        auto below = point;
        below[1] -= reach;
        if (const auto floor = floorAt(below,point[1]+.001F))
            tread = tread ? std::max(*tread,*floor) : *floor;
    }
    return tread;
}

template<std::size_t N, class Sweep>
float swingStepSweepLift(const std::array<internal::Vector3,N>& patch,
    const std::array<internal::Vector3,N>* previous, float candidateLift, float treadLift, Sweep sweep,
    SwingStepBlock* blocked = nullptr) {
    if (blocked) *blocked = SwingStepBlock::None;
    if (candidateLift <= treadLift) return candidateLift;
    constexpr float radius = .01F;
    const internal::Vector3 soleToCenter{0,radius+.001F,0};
    for (std::size_t i=0; i<N; ++i) {
        const auto center = internal::addVectors(patch[i],soleToCenter);
        auto fromTread = center;
        fromTread[1] += treadLift;
        auto candidate = center;
        candidate[1] += candidateLift;
        if (sweep(fromTread,internal::subtract(candidate,fromTread),radius)) {
            if (blocked) *blocked = SwingStepBlock::FromTread;
            return treadLift;
        }
        if (previous) {
            const auto from = internal::addVectors((*previous)[i],soleToCenter);
            const auto travel = internal::subtract(candidate,from);
            if (internal::vectorLength(travel)>1e-6F && sweep(from,travel,radius)) {
                if (blocked) *blocked = SwingStepBlock::FromPrevious;
                return treadLift;
            }
        }
    }
    return candidateLift;
}

template<std::size_t N, class Sweep>
bool swingStepRaisedPathClear(const std::array<internal::Vector3,N>& previous,
    const std::array<internal::Vector3,N>& destination, float maximumRise, Sweep sweep) {
    constexpr float radius = .01F;
    const internal::Vector3 soleToCenter{0,radius+.001F,0};
    const auto blocked = [&](const auto& from, const auto& to) {
        const auto travel = internal::subtract(to,from);
        return internal::vectorLength(travel)>1e-6F && sweep(from,travel,radius);
    };
    for (std::size_t i=0; i<N; ++i) {
        const auto start = internal::addVectors(previous[i],soleToCenter);
        const auto end = internal::addVectors(destination[i],soleToCenter);
        const float height = std::max(start[1],end[1])+.002F;
        if (height-start[1]>maximumRise) return false;
        auto aboveStart = start;
        auto aboveEnd = end;
        aboveStart[1] = aboveEnd[1] = height;
        if (blocked(start,aboveStart) || blocked(aboveStart,aboveEnd) || blocked(aboveEnd,end)) return false;
    }
    return true;
}

template<std::size_t N, class Sweep>
bool swingStepTreadPathClear(const std::array<internal::Vector3,N>& previous,
    const std::array<internal::Vector3,N>& destination, Sweep sweep) {
    constexpr float radius = .01F;
    const internal::Vector3 soleToCenter{0,radius+.001F,0};
    const auto blocked = [&](const auto& from, const auto& to) {
        const auto travel = internal::subtract(to,from);
        return internal::vectorLength(travel)>1e-6F && sweep(from,travel,radius);
    };
    const auto clear = [&](bool settleFirst) {
        for (std::size_t i=0; i<N; ++i) {
            const auto start = internal::addVectors(previous[i],soleToCenter);
            const auto end = internal::addVectors(destination[i],soleToCenter);
            if (settleFirst) {
                auto settled = start;
                settled[1] = end[1];
                if (blocked(start,settled) || blocked(settled,end)) return false;
            } else if (blocked(start,end)) return false;
        }
        return true;
    };
    return clear(true) || clear(false);
}

template<class SurfaceHeight>
SwingLandingCorrection swingLandingCorrection(const std::array<internal::Vector3,5>& patch,
    const internal::Vector3& forward, float previousOffset, float releaseLift, float elapsed,
    const SwingSoleSettings& settings, SurfaceHeight surfaceHeight) {
    const auto depthAt = [&](float distance) {
        const auto shift = internal::scaleVector(forward,distance);
        return solePatchDepth(patch,[&](const internal::Vector3& point) -> std::optional<float> {
            return surfaceHeight(internal::addVectors(point,shift));
        });
    };
    float offset = std::max(0.F,previousOffset-.9F*elapsed);
    float depth = depthAt(offset);
    if (depth > settings.maximumLift) {
        for (float candidate=offset+.01F; candidate<=std::min(.06F,settings.probeRadius)+1e-6F; candidate+=.01F) {
            const float candidateDepth = depthAt(candidate);
            if (candidateDepth <= settings.maximumLift) {
                offset = candidate;
                depth = candidateDepth;
                break;
            }
        }
    }
    return {offset,std::min(std::max(depth,releaseLift),settings.maximumLift)};
}

template<class SurfaceHeight>
float swingStepLead(const std::array<internal::Vector3,5>& patch, internal::Vector3 motion,
    const SwingSoleSettings& settings, SurfaceHeight surfaceHeight) {
    const float horizontal = std::hypot(motion[0],motion[2]);
    if (horizontal < .005F || horizontal > settings.probeRadius*2) return 0;
    motion = internal::scaleVector(motion,std::min(1.F,settings.probeRadius/horizontal));
    float depth = 0;
    for (const auto& point : patch) {
        const auto ahead = internal::addVectors(point,motion);
        const auto upper = surfaceHeight(ahead);
        if (!upper || *upper < point[1]-.01F) continue;
        // A surface already under the shoe is ordinary swing, not an approaching step.
        auto existing = point;
        existing[1] = *upper-.02F;
        if (!surfaceHeight(existing))
            depth=std::max(depth,*upper-std::min(point[1],ahead[1]));
    }
    return std::min({depth,.012F,settings.maximumLift});
}

// Forecast one pose ahead. Compare at the upper tread height to distinguish a new tread.
template<std::size_t N, class SurfaceHeight>
float swingStepForecastDepth(const std::array<internal::Vector3,N>& patch, internal::Vector3 motion,
    const SwingSoleSettings& settings, SurfaceHeight surfaceHeight) {
    const float horizontal = std::hypot(motion[0],motion[2]);
    if (horizontal < .005F || horizontal > settings.probeRadius*2) return 0;
    motion[1] = 0;
    motion = internal::scaleVector(motion,std::min(1.F,settings.probeRadius/horizontal));
    float depth = 0;
    for (const auto& point : patch) {
        const auto upper = surfaceHeight(internal::addVectors(point,motion));
        if (!upper || *upper <= point[1]) continue;
        auto currentColumn = point;
        currentColumn[1] = *upper-.02F;
        if (!surfaceHeight(currentColumn)) depth = std::max(depth,*upper-point[1]);
    }
    return depth;
}

template<class SurfaceHeight>
float swingSoleLift(const internal::Vector3& lowest, const SwingSoleSettings& settings, SurfaceHeight surfaceHeight) {
    const auto center = surfaceHeight(lowest);
    if (!center || *center <= lowest[1]) return 0;
    std::array<float,2> rise{};
    for (std::size_t axis=0; axis<rise.size(); ++axis) {
        for (const float sign : {-1.F,1.F}) {
            auto sample = lowest;
            sample[2*axis] += sign*settings.probeRadius;
            const auto surface = surfaceHeight(sample);
            if (!surface) return 0;
            rise[axis] = std::max(rise[axis],std::abs(*surface-*center));
        }
    }
    if (std::hypot(rise[0],rise[1]) > settings.probeRadius*settings.maximumGrade) return 0;
    const float depth = *center-lowest[1];
    return std::min(depth+std::min(depth,.0005F),settings.maximumLift);
}
}
