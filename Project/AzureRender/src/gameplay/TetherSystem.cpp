#include "gameplay/SharedSystems.hpp"
#include "gameplay/SystemConfiguration.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "scene/TransformEditing.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <vector>

namespace azurerender::gameplay {
namespace {
using Json = nlohmann::json;
using Vec = internal::Vector3;
using Pose = ecs::TransformComponent;
using Parents = std::map<std::string, std::string>;
constexpr std::size_t maxLinks = 512;

float number(const Json& value, float minimum, float maximum, const char* field) {
    if (value.is_number()) {
        const auto result = value.get<float>();
        if (result >= minimum && result <= maximum) return result;
    }
    throw std::invalid_argument("Invalid tether parameter: " + std::string(field));
}

Vec vectorField(const Json& value, const char* name, Vec fallback) {
    if (!value.contains(name)) return fallback;
    const auto& array = value.at(name);
    if (!array.is_array() || array.size() != 3)
        throw std::invalid_argument("Expected a tether vector: " + std::string(name));
    Vec result{};
    for (unsigned i = 0; i < 3; ++i) result[i] = number(array[i], -100000, 100000, name);
    return result;
}

struct Binding {
    std::string node;
    ecs::EntityHandle handle;

    void bind(RuntimeLifecycle& runtime) {
        const auto entity = runtime.entity(node);
        if (!runtime.world().has<Pose>(entity)) throw std::invalid_argument("Missing transform: " + node);
        handle = runtime.world().handle(entity);
    }
    Pose* get(ecs::World& world) const {
        return world.valid(handle) ? world.tryGet<Pose>(handle.entity) : nullptr;
    }
};

struct Endpoint {
    std::string node;
    Vec offset;
    std::vector<Binding> ancestry;

    explicit Endpoint(const Json& value) {
        fields(value, {"node", "offset"});
        node = text(value, "node");
        offset = vectorField(value, "offset", {});
    }
    void bind(RuntimeLifecycle& runtime, const Parents& parents, const std::set<std::string>& driven) {
        ancestry.clear();
        for (auto id = node; !id.empty(); id = parents.at(id)) {
            if (driven.count(id)) throw std::invalid_argument("Tether depends on a driven link: " + id);
            ancestry.push_back({id, {}});
            ancestry.back().bind(runtime);
        }
    }
    Vec position(ecs::World& world) const {
        auto p = offset;
        for (const auto& binding : ancestry) {
            const auto* pose = binding.get(world);
            if (!pose) throw std::invalid_argument("Lost transform: " + binding.node);
            p = internal::transformPosition(scene::composeTrs(pose->translation, pose->rotation, pose->scale), p);
        }
        return p;
    }
};

// Round max(rest, span) over the take-up interval. Fourth-order contact at
// either end keeps the square-root sag velocity continuous on pulling taut.
double workingLength(double rest, double span, double takeUp) {
    const double distance = std::abs(rest - span);
    if (distance >= takeUp) return std::max(rest, span);
    const double t = .5 * (1. - distance / takeUp);
    return std::max(rest, span) + takeUp * t*t*t*t * (5. - 6.*t + 2.*t*t);
}

struct Catenary {
    Vec chord, up, across;
    double length, a = 0, s0 = 0, originX = 0, originY = 0;

    Catenary(Vec delta, Vec load, float rest, float takeUp) {
        const float span = internal::vectorLength(delta);
        chord = internal::scaleVector(delta, 1.F / span);
        length = workingLength(rest, span, takeUp);
        if (length - span < span * 1e-8) return;
        up = internal::scaleVector(load, -1);
        auto normal = internal::cross(chord, up);
        if (internal::vectorLength(normal) < 1e-5F) {
            // A vertical slack line has no preferred bending plane.
            const Vec reference = std::abs(chord[0]) < .9F ? Vec{1,0,0} : Vec{0,0,1};
            normal = internal::cross(chord, reference);
            up = internal::normalize(internal::cross(normal, chord));
        }
        across = internal::normalize(internal::cross(up, normal));
        const double horizontal = internal::dot(delta, across);
        const double height = internal::dot(delta, up);
        // q = horizontal/(2a). sinh(q)/q increases from one to infinity.
        const double ratio = std::sqrt(1. + (length-span)*(length+span)/(horizontal*horizontal));
        double lo = 0, hi = 48;
        for (int i = 0; i < 40; ++i) {
            const double q = (lo+hi)*.5;
            if (std::sinh(q) < ratio*q) lo = q;
            else hi = q;
        }
        const double q = (lo+hi)*.5;
        a = horizontal/(2.*q);
        s0 = .5 * (height/std::tanh(q) - length);
        originX = a*std::asinh(s0/a);
        originY = std::hypot(a, s0);
    }

    // The link's local +Y points back along the line, towards its start.
    void sample(double distance, Vec& offset, Vec& axis) const {
        if (a == 0) {
            offset = internal::scaleVector(chord, static_cast<float>(distance));
            axis = internal::scaleVector(chord, -1);
            return;
        }
        const double s = s0 + distance;
        const double height = std::hypot(a, s);
        const double x = a*std::asinh(s/a) - originX;
        for (unsigned k = 0; k < 3; ++k) {
            offset[k] = static_cast<float>(x*across[k] + (height-originY)*up[k]);
            axis[k] = static_cast<float>(-(a*across[k] + s*up[k])/height);
        }
    }
};

// Parallel transport on a planar catenary preserves the angle to its
// binormal. Establish the reference frame once, even for very steep bends.
struct LinkFrame {
    Vec binormal;
    float cosine, sine;

    explicit LinkFrame(const Catenary& curve) {
        const Vec back = internal::scaleVector(curve.chord, -1);
        const Vec reference = std::abs(back[0]) < .95F ? Vec{1,0,0} : Vec{0,1,0};
        const Vec transverse = internal::normalize(internal::cross(reference, back));
        binormal = curve.a == 0 ? transverse : internal::normalize(internal::cross(curve.across, curve.up));
        cosine = internal::dot(transverse, binormal);
        sine = internal::dot(internal::cross(back, transverse), binormal);
    }
    Vec rotation(Vec axis, float roll, const Vec& previous) const {
        const auto angle = roll * .01745329252F;
        const float c = std::cos(angle), s = std::sin(angle);
        const Vec radius = internal::cross(axis, binormal);
        const auto x = internal::addVectors(internal::scaleVector(radius, cosine*c + sine*s),
                                            internal::scaleVector(binormal, sine*c - cosine*s));
        const auto z = internal::cross(x, axis);
        const auto rotation = scene::decomposeTrs({
            x[0], x[1], x[2], 0, axis[0], axis[1], axis[2], 0,
            z[0], z[1], z[2], 0, 0, 0, 0, 1}).rotation;

        // Choose equivalent Euler angles close to the previous fixed step
        // so that render interpolation does not turn through a half-circle.
        const auto distance = [&](const Vec& value) {
            float sum = 0;
            for (unsigned k = 0; k < 3; ++k) sum += std::abs(std::remainder(value[k]-previous[k], 360.F));
            return sum;
        };
        const Vec other{std::remainder(rotation[0]+180.F, 360.F), std::remainder(180.F-rotation[1], 360.F),
                        std::remainder(rotation[2]+180.F, 360.F)};
        return distance(rotation) <= distance(other) ? rotation : other;
    }
};

struct Link {
    Binding binding;
    float roll;
    float scaleY = 1;
};

struct Line {
    std::string whenNode;
    Endpoint start, end;
    Vec load;
    float rest, takeUp = 0;
    std::vector<Link> links;
    bool active = false;
    bool collapsed = false;

    Line(const Json& entry, std::set<std::string>& driven)
        : start(entry.at("start")), end(entry.at("end")) {
        fields(entry, {"whenNode", "start", "end", "lengthMeters", "takeUpMeters",
                       "bend", "rollDegrees", "twistDegrees", "links"});
        if (entry.contains("whenNode")) whenNode = text(entry, "whenNode");
        rest = number(entry.at("lengthMeters"), .001F, 100000, "lengthMeters");
        if (entry.contains("takeUpMeters")) takeUp = number(entry.at("takeUpMeters"), 0, rest, "takeUpMeters");
        load = vectorField(entry, "bend", {0,-1,0});
        if (internal::vectorLength(load) < 1e-6F) throw std::invalid_argument("Tether bend direction is zero");
        load = internal::normalize(load);
        const auto angle = [&](const char* key) { return entry.contains(key) ? number(entry.at(key), -360, 360, key) : 0.F; };
        const float roll = angle("rollDegrees"), twist = angle("twistDegrees");
        const auto& names = entry.at("links");
        if (!names.is_array() || names.empty() || names.size() > maxLinks)
            throw std::invalid_argument("Tether requires 1 to 512 links");
        for (const auto& name : names) {
            const auto id = name.get<std::string>();
            if (id.empty() || !driven.insert(id).second) throw std::invalid_argument("Empty or repeated tether link: " + id);
            links.push_back({{id, {}}, std::remainder(roll + twist * static_cast<float>(links.size()), 360.F)});
        }
    }

    void warn(const std::string& reason) const {
        RuntimeDiagnostics::instance().warning("tether", start.node + " -> " + end.node + ": " + reason);
    }
    void bind(RuntimeLifecycle& runtime, const Parents& parents, const std::set<std::string>& driven) {
        start.bind(runtime, parents, driven);
        end.bind(runtime, parents, driven);
        for (auto& link : links) {
            link.binding.bind(runtime);
            if (!parents.at(link.binding.node).empty())
                throw std::invalid_argument("Tether link must be a root node: " + link.binding.node);
            link.scaleY = link.binding.get(runtime.world())->scale[1];
        }
        collapsed = false;
        active = true;
    }
    void update(ecs::World& world) {
        const auto origin = start.position(world);
        const auto delta = internal::subtract(end.position(world), origin);
        const float span = internal::vectorLength(delta);
        if (!std::isfinite(span)) throw std::invalid_argument("Non-finite tether span");
        if (span < .00001F) {
            if (!collapsed) warn("Coincident endpoints, holding last pose");
            collapsed = true;
            return;
        }
        collapsed = false;
        std::array<Pose*, maxLinks> poses;
        for (std::size_t i = 0; i < links.size(); ++i) {
            const auto& binding = links[i].binding;
            poses[i] = binding.get(world);
            if (!poses[i]) throw std::invalid_argument("Lost link: " + binding.node);
        }
        const Catenary curve(delta, load, rest, takeUp);
        const LinkFrame frame(curve);
        const double pitch = curve.length / static_cast<double>(links.size());
        for (std::size_t i = 0; i < links.size(); ++i) {
            Vec offset, axis;
            curve.sample((static_cast<double>(i) + .5)*pitch, offset, axis);
            poses[i]->translation = internal::addVectors(origin, offset);
            poses[i]->rotation = frame.rotation(axis, links[i].roll, poses[i]->rotation);
            poses[i]->scale[1] = links[i].scaleY * static_cast<float>(curve.length / rest);
        }
    }
};

class Tether final : public IRuntimeSystem {
    std::set<std::string> driven_;
    std::vector<Line> lines_;
public:
    explicit Tether(const Json& config) {
        fields(config, {"lines"});
        const auto& lines = config.at("lines");
        if (!lines.is_array() || lines.empty() || lines.size() > 32)
            throw std::invalid_argument("Tether requires 1 to 32 lines");
        for (const auto& line : lines) lines_.emplace_back(line, driven_);
        for (const auto& line : lines_)
            if (driven_.count(line.start.node) || driven_.count(line.end.node))
                throw std::invalid_argument("Tether endpoints cannot be driven links");
    }
    void sceneChanged(RuntimeSystemContext& c) override {
        Parents parents;
        for (auto& line : lines_) {
            line.active = false;
            if (!line.whenNode.empty() && c.runtime.entity(line.whenNode) == ecs::kInvalidEntity) continue;
            if (parents.empty()) {
                const auto scene = c.runtime.snapshotScene();
                for (const auto& node : scene.nodes) parents.emplace(node.id, node.parentId);
            }
            try {
                line.bind(c.runtime, parents, driven_);
            } catch (const std::invalid_argument& error) {
                line.warn(error.what());
            }
        }
        fixedStep(c);
    }
    void fixedStep(RuntimeSystemContext& c) override {
        for (auto& line : lines_) {
            if (!line.active) continue;
            try {
                line.update(c.runtime.world());
            } catch (const std::invalid_argument& error) {
                line.active = false;
                line.warn(error.what());
            }
        }
    }
};
} // namespace

std::unique_ptr<IRuntimeSystem> tetherSystem(const nlohmann::json& config) {
    return std::make_unique<Tether>(config);
}
} // namespace azurerender::gameplay
