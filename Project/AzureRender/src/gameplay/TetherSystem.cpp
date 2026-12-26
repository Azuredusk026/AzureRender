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

Vec referenceNormal(Vec back) {
    const Vec reference = std::abs(back[0]) < .95F ? Vec{1,0,0} : Vec{0,1,0};
    return internal::normalize(internal::cross(reference, back));
}

// Parallel transport on a planar catenary preserves the angle to its
// binormal. Establish the reference frame once, even for very steep bends.
struct LinkFrame {
    Vec binormal;
    float cosine, sine;

    explicit LinkFrame(const Catenary& curve) {
        const Vec back = internal::scaleVector(curve.chord, -1);
        const Vec transverse = referenceNormal(back);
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

// Parallel transport a unit normal by the shortest rotation of the tangent.
// A half turn is ambiguous. Retain the old normal in that case.
Vec transportNormal(Vec n, Vec from, Vec to) {
    const float d = 1.F + internal::dot(from, to);
    if (d > 1.e-5F)
        n = internal::subtract(n, internal::scaleVector(internal::addVectors(from, to),
                                                       internal::dot(n, to) / d));
    return internal::normalize(internal::subtract(n, internal::scaleVector(to, internal::dot(n, to))));
}

struct ChainMotion {
    // Positions relative to the moving first anchor, velocities in world space.
    struct Joint { Vec position{}, velocity{}, next{}; };
    struct Constraint {
        Vec direction{};
        double lower = 0, inverse = 0, weight = 0;
    };
    std::vector<Joint> joints;
    std::vector<Constraint> rows;
    Vec acceleration{}, previousOrigin{}, back{}, transverse{};
    float drag = 0;
    bool ready = false, slack = false;

    void configure(const Json& data, std::size_t count, Vec load) {
        fields(data, {"acceleration", "dampingPerSecond"});
        if (count < 2) throw std::invalid_argument("Dynamic tether requires at least two links");
        acceleration = internal::scaleVector(load, number(data.at("acceleration"), .01F, 100.F, "acceleration"));
        drag = number(data.at("dampingPerSecond"), 0.F, 100.F, "dampingPerSecond");
        joints.resize(count + 1);
        rows.resize(count);
    }

    // Project all segment lengths together. With fixed ends and equal internal
    // masses, J J^T is tridiagonal. Solving it propagates tension across the
    // whole line without the directional bias of sequential pair corrections.
    bool project(float pitch) {
        const auto count = rows.size();
        const float tolerance = pitch * std::max(1.e-5F, 2.e-7F * static_cast<float>(count));
        for (int iteration = 0; iteration < 8; ++iteration) {
            float error = 0;
            for (std::size_t i = 0; i < count; ++i) {
                auto& row = rows[i];
                const Vec edge = internal::subtract(joints[i+1].next, joints[i].next);
                const float length = internal::vectorLength(edge);
                if (!(length > 1.e-6F * pitch) || !std::isfinite(length)) return false;
                row.direction = internal::scaleVector(edge, 1.F / length);
                error = std::max(error, std::abs(pitch-length));
                double diagonal = (i == 0 || i+1 == count) ? 1. : 2.;
                row.weight = pitch - length;
                if (i > 0) {
                    const auto& last = rows[i-1];
                    row.lower = -internal::dot(row.direction, last.direction);
                    diagonal -= row.lower * row.lower * last.inverse;
                    row.weight -= row.lower * last.weight;
                }
                if (diagonal < 1.e-7) return false;
                row.inverse = 1. / diagonal;
                row.weight *= row.inverse;
            }
            if (error <= tolerance) return true;
            for (auto i = count-1; i > 0; --i) {
                auto& prior = rows[i-1];
                prior.weight -= prior.inverse * rows[i].lower * rows[i].weight;
                auto& point = joints[i].next;
                for (unsigned k = 0; k < 3; ++k)
                    point[k] += static_cast<float>(prior.weight * prior.direction[k]
                                                  - rows[i].weight * rows[i].direction[k]);
            }
        }
        return false;
    }

    bool integrate(Vec motion, Vec delta, float pitch, float dt) {
        // Subdivide both the motion of the pins and the force step. A single
        // projection per frame can excite alternating bends at a moving pin.
        constexpr int steps = 3;
        const float h = dt / steps;
        const Vec shift = internal::scaleVector(motion, 1.F/steps);
        const Vec start = joints.back().position;
        const Vec travel = internal::subtract(delta, start);
        const Vec impulse = internal::scaleVector(acceleration, h);
        for (int step = 1; step <= steps; ++step) {
            joints.back().next = step == steps ? delta :
                internal::addVectors(start, internal::scaleVector(travel, static_cast<float>(step)/steps));
            for (std::size_t i = 1; i < rows.size(); ++i) {
                auto& p = joints[i];
                const Vec v = internal::addVectors(p.velocity, impulse);
                p.next = internal::addVectors(internal::subtract(p.position, shift),
                                              internal::scaleVector(v, h/(1.F+drag*h)));
            }
            if (!project(pitch)) return false;
            for (auto& p : joints) {
                const Vec move = internal::addVectors(internal::subtract(p.next, p.position), shift);
                p.velocity = internal::scaleVector(move, 1.F/h);
                p.position = p.next;
            }
        }
        return true;
    }

    bool advance(Vec origin, Vec delta, const Catenary& curve, float pitch, float dt) {
        if (rows.empty()) return false;
        const Vec motion = internal::subtract(origin, previousOrigin);
        const Vec tipMotion = internal::addVectors(motion, internal::subtract(delta, joints.back().position));
        const bool continuous = ready && dt > 0 && internal::vectorLength(motion) < pitch &&
                                internal::vectorLength(tipMotion) < pitch;
        // A taut line has no lateral motion. Keep its orientation across
        // take-up, and seed a fresh bend on the first slack step.
        if (!continuous || !slack || curve.a == 0 || !integrate(motion, delta, pitch, dt)) {
            joints.front().next = {};
            joints.back().next = delta;
            for (std::size_t i = 1; i < rows.size(); ++i) {
                Vec axis;
                curve.sample(static_cast<double>(i)*pitch, joints[i].next, axis);
            }
            if (curve.a != 0 && !project(pitch)) {
                ready = false;
                return false;
            }
            for (auto& p : joints) {
                p.velocity = {};
                p.position = p.next;
            }
        }
        const auto direction = internal::scaleVector(curve.chord, -1.F);
        transverse = continuous ? transportNormal(transverse, back, direction) : referenceNormal(direction);
        back = direction;
        previousOrigin = origin;
        ready = true;
        slack = curve.a != 0;
        return true;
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
    ChainMotion dynamics;
    bool active = false;
    bool collapsed = false;

    Line(const Json& entry, std::set<std::string>& driven)
        : start(entry.at("start")), end(entry.at("end")) {
        fields(entry, {"whenNode", "start", "end", "lengthMeters", "takeUpMeters",
                       "bend", "rollDegrees", "twistDegrees", "links", "dynamics"});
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
        if (entry.contains("dynamics")) dynamics.configure(entry.at("dynamics"), names.size(), load);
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
        dynamics.ready = false;
        active = true;
    }
    void update(ecs::World& world, float dt) {
        const auto origin = start.position(world);
        const auto delta = internal::subtract(end.position(world), origin);
        const float span = internal::vectorLength(delta);
        if (!std::isfinite(span)) throw std::invalid_argument("Non-finite tether span");
        if (span < .00001F) {
            if (!collapsed) warn("Coincident endpoints, holding last pose");
            dynamics.ready = false;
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
        LinkFrame frame(curve);
        const double pitch = curve.length / static_cast<double>(links.size());
        const bool moving = dynamics.advance(origin, delta, curve, static_cast<float>(pitch), dt);
        Vec priorAxis = dynamics.back;
        if (moving) {
            frame.binormal = dynamics.transverse;
            frame.cosine = 1;
            frame.sine = 0;
        }
        for (std::size_t i = 0; i < links.size(); ++i) {
            Vec offset, axis;
            if (moving) {
                const auto& a = dynamics.joints[i].position;
                const auto& b = dynamics.joints[i+1].position;
                offset = internal::scaleVector(internal::addVectors(a,b), .5F);
                axis = internal::normalize(internal::subtract(a,b));
                frame.binormal = transportNormal(frame.binormal, priorAxis, axis);
                priorAxis = axis;
            } else {
                curve.sample((static_cast<double>(i) + .5)*pitch, offset, axis);
            }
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
                line.update(c.runtime.world(), static_cast<float>(c.fixedStep));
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
