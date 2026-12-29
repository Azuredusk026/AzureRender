#include "render/features/strands/StrandGroom.hpp"

#include "assets/GltfLoader.hpp"
#include "foundation/LinearMath.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace azurerender::strands {
namespace {
using namespace internal;
using Vec3 = Vector3;
using Index = std::uint32_t;
using Triangle = std::array<Index, 3>;

struct Sample {
    Vec3 point, normal, flow, color;
    float length;
};

Vec4 pack(Vec3 v, float w) { return {v[0], v[1], v[2], w}; }
Vec3 unit(Vec3 v, Vec3 fallback) {
    const float d = dot(v, v);
    return d > 1.e-14F ? scaleVector(v, 1.F / std::sqrt(d)) : fallback;
}
Vec3 project(Vec3 v, Vec3 n) { return subtract(v, scaleVector(n, dot(n, v))); }
float sign(float x) { return x < 0 ? -1.F : 1.F; }

Vec3 decodeFlow(std::array<float, 2> chart) {
    for (float x : chart)
        if (!(x >= 0.F && x <= 1.F)) throw std::invalid_argument("Groom TEXCOORD_1 must be in [0,1]");
    const float x = chart[0] * 2.F - 1.F, y = chart[1] * 2.F - 1.F;
    const float z = 1.F - std::abs(x) - std::abs(y);
    return normalize(z >= 0 ? Vec3{x, y, z} :
        Vec3{(1.F - std::abs(y)) * sign(x), (1.F - std::abs(x)) * sign(y), z});
}

Index snorm(float x) { return static_cast<Index>(std::lround(std::clamp(x, -1.F, 1.F) * 32767.F)) & 65535U; }
Index encode(Vec3 d) {
    const float s = std::abs(d[0]) + std::abs(d[1]) + std::abs(d[2]);
    const float x = d[0] / s, y = d[1] / s;
    if (d[2] >= 0) return snorm(x) | (snorm(y) << 16);
    return snorm((1.F - std::abs(y)) * sign(x)) | (snorm((1.F - std::abs(x)) * sign(y)) << 16);
}
Index pigment(Vec3 c, float variation) {
    Index result = static_cast<Index>(variation * 255.F) << 24;
    for (unsigned i = 0; i < 3; ++i)
        result |= static_cast<Index>(std::lround(255.F * std::sqrt(std::clamp(c[i], 0.F, 1.F)))) << (8 * i);
    return result;
}

Index scramble(Index x) {
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    return x ^ (x >> 16);
}
float fraction(Index value) { return static_cast<float>(value >> 8) * (1.F / 16777216.F); }

// Sampling the whole surface with each prefix keeps density changes spatially uniform.
// The RGB and comb vectors are interpolated in linear object space, across octahedral seams.
class Surface {
    struct Face { Triangle vertex; double limit; };
    std::vector<Face> faces_;
    std::vector<Sample> vertices_;
    std::array<Index, 3> phase_;
public:
    Surface(const LoadedAsset& mesh, const scene::MeshStrands& settings)
        : phase_{scramble(settings.seed), scramble(settings.seed + 1), scramble(settings.seed + 2)} {
        if (mesh.vertices.empty() || mesh.indices.size() % 3 || mesh.hasSkin || !mesh.jointNodes.empty() ||
            !mesh.morphRanges.empty() || mesh.morphTargetCount)
            throw std::invalid_argument("Strand growth requires a rigid triangle mesh");
        if (settings.groomMap && (mesh.vertexColors.size() != mesh.vertices.size() ||
                                  mesh.texcoord1.size() != mesh.vertices.size()))
            throw std::invalid_argument("Mapped groom requires COLOR_0 and TEXCOORD_1");
        if (settings.groomMap)
            for (const auto& primitive : mesh.primitives)
                if (!primitive.hasTexcoord1)
                    throw std::invalid_argument("Each mapped growth primitive needs TEXCOORD_1");
        vertices_.reserve(mesh.vertices.size());
        for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
            const auto& v = mesh.vertices[i];
            for (const auto& vec : {v.position, v.normal})
                for (float x : vec) if (!std::isfinite(x)) throw std::invalid_argument("Non-finite growth vertex");
            const auto c = settings.groomMap ? mesh.vertexColors[i] : Vec4{1, 1, 1, 1};
            for (float x : c) if (!(x >= 0 && x <= 1)) throw std::invalid_argument("Invalid groom pigment or mask");
            const auto n = unit(v.normal, {0, 0, 0});
            vertices_.push_back({v.position, n, settings.groomMap ? decodeFlow(mesh.texcoord1[i]) : n,
                                 {c[0], c[1], c[2]}, c[3]});
        }
        double area = 0;
        for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
            const Triangle tri{mesh.indices[i], mesh.indices[i + 1], mesh.indices[i + 2]};
            if (*std::max_element(tri.begin(), tri.end()) >= vertices_.size())
                throw std::invalid_argument("Strand growth index exceeds vertex count");
            const auto& a = vertices_[tri[0]];
            const auto& b = vertices_[tri[1]];
            const auto& c = vertices_[tri[2]];
            if (std::max({a.length, b.length, c.length}) <= 0) continue;
            const double weight = .5 * vectorLength(cross(subtract(b.point, a.point), subtract(c.point, a.point)));
            if (!std::isfinite(weight)) throw std::invalid_argument("Invalid strand growth area");
            if (weight > 1.e-14) faces_.push_back({tri, area += weight});
        }
        if (faces_.empty()) throw std::invalid_argument("Strand growth surface has no unmasked area");
    }
    double area() const { return faces_.back().limit; }
    Sample at(Index i) const {
        const double target = (double(phase_[0] + 0x9e3779b9U * i) / 4294967296.) * area();
        const auto face = std::upper_bound(faces_.begin(), faces_.end(), target,
            [](double x, const Face& f) { return x < f.limit; });
        const auto& a = vertices_[face->vertex[0]];
        const auto& b = vertices_[face->vertex[1]];
        const auto& c = vertices_[face->vertex[2]];
        const float root = std::sqrt(fraction(phase_[1] + i * 0x6a09e667U));
        const float v = root * fraction(phase_[2] + i * 0xbb67ae85U);
        const float u = root - v, w = 1.F - root;
        auto blend = [&](Vec3 Sample::* member) {
            return addVectors(scaleVector(a.*member, w),
                addVectors(scaleVector(b.*member, u), scaleVector(c.*member, v)));
        };
        auto n = blend(&Sample::normal);
        if (dot(n, n) < 1.e-10F) n = cross(subtract(b.point, a.point), subtract(c.point, a.point));
        n = unit(n, {0, 1, 0});
        auto flow = unit(blend(&Sample::flow), n);
        if (dot(flow, n) < .1F) flow = normalize(addVectors(project(flow, n), scaleVector(n, .1F)));
        return {blend(&Sample::point), n, flow, blend(&Sample::color), w * a.length + u * b.length + v * c.length};
    }
};

// A balanced spatial index avoids an all-pairs search during loading. The normal
// penalty discourages coupling two sides of a thin sheet or two opposing tufts.
class NearestGuides {
    struct Pair {
        Index first{}, second{};
        float d0 = std::numeric_limits<float>::max(), d1 = d0;
    };
    std::vector<Sample> guides_;
    std::vector<Index> order_;
    float penalty_;

    void split(Index lo, Index hi, Index axis) {
        if (lo + 1 >= hi) return;
        const auto mid = (lo + hi) / 2;
        std::nth_element(order_.begin() + lo, order_.begin() + mid, order_.begin() + hi,
            [&](Index a, Index b) {
                const auto x = guides_[a].point[axis], y = guides_[b].point[axis];
                return x == y ? a < b : x < y;
            });
        split(lo, mid, (axis + 1) % 3);
        split(mid + 1, hi, (axis + 1) % 3);
    }
    void search(const Sample& s, Index lo, Index hi, Index axis, Pair& result) const {
        if (lo >= hi) return;
        const auto mid = (lo + hi) / 2, idx = order_[mid];
        const auto& g = guides_[idx];
        const auto delta = subtract(s.point, g.point);
        const float d = dot(delta, delta) + penalty_ * std::max(0.F, 1.F - dot(s.normal, g.normal));
        if (d < result.d0) result = {idx, result.first, d, result.d0};
        else if (d < result.d1) { result.d1 = d; result.second = idx; }
        const unsigned next = (axis + 1) % 3;
        const bool left = delta[axis] <= 0;
        search(s, left ? lo : mid + 1, left ? mid : hi, next, result);
        if (delta[axis] * delta[axis] <= result.d1)
            search(s, left ? mid + 1 : lo, left ? hi : mid, next, result);
    }
public:
    NearestGuides(const Surface& surface, Groom& groom, Index count)
        : order_(count), penalty_(static_cast<float>(surface.area() / count * 1.8)) {
        guides_.reserve(count);
        groom.anchors.reserve(count);
        for (Index i = 0; i < count; ++i) {
            const auto s = surface.at(i + 0xb3959U);
            guides_.push_back(s);
            groom.anchors.push_back({pack(s.point, std::max(.02F, s.length)), pack(s.flow, 0), pack(s.normal, 0)});
        }
        std::iota(order_.begin(), order_.end(), 0U);
        split(0, count, 0);
    }
    Root bind(const Sample& s, Index random) const {
        Pair best;
        search(s, 0, static_cast<Index>(order_.size()), 0, best);
        const auto& guide = guides_[best.first];
        const auto offset = project(subtract(guide.point, s.point), s.normal);
        const float weight = best.d0 / std::max(1.e-18F, best.d0 + best.d1);
        const float grain = fraction(random);
        const float tuft = fraction(scramble(best.first));
        const float length = s.length * (.67F + .33F * grain + .25F * tuft + (grain > .974F ? .24F : 0.F));
        const auto scatter = project({2 * fraction(scramble(random)) - 1, 2 * fraction(scramble(random + 1)) - 1,
                                      2 * fraction(scramble(random + 2)) - 1}, s.normal);
        const auto flow = unit(addVectors(s.flow, scaleVector(scatter, .22F)), s.normal);
        return {pack(s.point, length), encode(s.normal), encode(flow), pigment(s.color, grain),
                best.first | (best.second << 16), pack(offset, weight)};
    }
};
} // namespace

Groom buildGroom(const LoadedAsset& mesh, const scene::MeshStrands& settings) {
    if (!settings.capacity || settings.capacity > settings.maxRoots || !settings.guides || settings.guides > settings.maxGuides)
        throw std::invalid_argument("Invalid strand capacity or guide count");
    const Surface surface(mesh, settings);
    Groom result;
    result.area = surface.area();
    const NearestGuides guides(surface, result, settings.guides);
    result.roots.reserve(settings.capacity);
    for (Index i = 0; i < settings.capacity; ++i)
        result.roots.push_back(guides.bind(surface.at(i), scramble(i ^ scramble(settings.seed))));
    return result;
}
} // namespace azurerender::strands
