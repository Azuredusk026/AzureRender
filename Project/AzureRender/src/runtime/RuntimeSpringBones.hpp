#pragma once

#include "animation/ExpressionPose.hpp"
#include "animation/PresentedPose.hpp"
#include "animation/QuaternionMath.hpp"
#include "animation/SpringBone.hpp"
#include "scene/TransformEditing.hpp"
#include <map>
#include <set>

namespace azurerender {

class RuntimeSpringBones {
    using Matrix = internal::Matrix4;
    using Point = internal::Vector3;

    struct Chain {
        std::string id;
        std::vector<std::string> paths;
        std::vector<std::string> colliderGroups;
        std::vector<std::size_t> colliderIndices;
        std::vector<std::size_t> nodes;
        std::vector<SpringBoneTail> tails;
        SpringBoneSettings settings;
    };

    struct Collider {
        std::string path;
        std::string group;
        std::size_t node = 0;
        SpringBoneCapsule local;
    };

public:
    explicit RuntimeSpringBones(const nlohmann::json& config) {
        if (!config.is_object() || config.at("schemaVersion") != 1)
            throw std::invalid_argument("springBones.schemaVersion must be one");
        resetDistance_ = config.value("resetDistance", .75F);
        if (!(resetDistance_ >= .1F && resetDistance_ <= 10.F))
            throw std::invalid_argument("Invalid springBones.resetDistance");
        const auto& chains = config.at("chains");
        if (!chains.is_array() || chains.empty() || chains.size() > 32)
            throw std::invalid_argument("Expected one to thirty-two spring bone chains");
        std::set<std::string> names;
        std::size_t count = 0;
        for (const auto& row : chains) {
            Chain chain;
            chain.id = row.at("id").get<std::string>();
            chain.paths = row.at("bones").get<std::vector<std::string>>();
            if (chain.id.empty() || !names.insert(chain.id).second ||
                chain.paths.size() < 2 || chain.paths.size() > 12)
                throw std::invalid_argument("Invalid or duplicate spring bone chain");
            count += chain.paths.size() - 1;
            auto& tune = chain.settings;
            tune.stiffness = row.value("stiffness", tune.stiffness);
            tune.damping = row.value("damping", tune.damping);
            tune.inertia = row.value("inertia", tune.inertia);
            tune.radius = row.value("radius", tune.radius);
            tune.gravity = row.value("gravity", tune.gravity);
            if (!(tune.stiffness >= 0 && tune.stiffness <= 250 && tune.damping >= 0 && tune.damping <= 50 &&
                  tune.inertia >= 0 && tune.inertia <= 1 && tune.radius >= 0 && tune.radius <= .5F &&
                  internal::dot(tune.gravity,tune.gravity) <= 900))
                throw std::invalid_argument("Invalid spring bone settings");
            if (row.contains("colliderGroups")) {
                const auto& groups = row.at("colliderGroups");
                if (!groups.is_array() || groups.empty() || groups.size() > 16)
                    throw std::invalid_argument("Invalid spring bone colliderGroups");
                std::set<std::string> seenGroups;
                for (const auto& g : groups) {
                    const auto groupName = g.get<std::string>();
                    if (groupName.empty() || !seenGroups.insert(groupName).second)
                        throw std::invalid_argument("Invalid or duplicate spring bone collider group");
                    chain.colliderGroups.push_back(groupName);
                }
            }
            chains_.push_back(std::move(chain));
        }
        if (count > 128) throw std::invalid_argument("Spring bone joint budget exceeded");
        if (config.contains("colliders")) {
            const auto& colliders = config.at("colliders");
            if (!colliders.is_array() || colliders.size() > 24)
                throw std::invalid_argument("Spring bone collider budget exceeded");
            for (const auto& row : colliders) {
                Collider collider;
                collider.path = row.at("bone").get<std::string>();
                if (row.contains("group")) {
                    collider.group = row.at("group").get<std::string>();
                    if (collider.group.empty())
                        throw std::invalid_argument("Spring bone collider group must be non-empty");
                }
                collider.local.start = row.at("start").get<Point>();
                collider.local.end = row.at("end").get<Point>();
                collider.local.radius = row.at("radius").get<float>();
                if (!(internal::dot(collider.local.start,collider.local.start) <= 100 &&
                      internal::dot(collider.local.end,collider.local.end) <= 100 &&
                      collider.local.radius > 0 && collider.local.radius <= 2))
                    throw std::invalid_argument("Invalid spring bone capsule");
                colliders_.push_back(std::move(collider));
            }
        }
        for (auto& chain : chains_) {
            chain.colliderIndices.clear();
            for (std::size_t v = 0; v < colliders_.size(); ++v) {
                if (chain.colliderGroups.empty() ||
                    std::find(chain.colliderGroups.begin(), chain.colliderGroups.end(), colliders_[v].group) !=
                        chain.colliderGroups.end()) {
                    chain.colliderIndices.push_back(v);
                }
            }
        }
    }

    void bind(const std::string& path,
              std::shared_ptr<const LoadedAsset> preloadedMesh = {},
              std::shared_ptr<const PreparedAssetAnimations> preloadedAnimations = {}) {
        if (mesh_ && path == path_ && (!preloadedMesh || mesh_ == preloadedMesh)) return;
        auto mesh = preloadedMesh ? std::move(preloadedMesh) : std::make_shared<const LoadedAsset>(loadGltfAsset(path));
        auto prepared = preloadedAnimations ? std::move(preloadedAnimations)
                                            : std::make_shared<const PreparedAssetAnimations>(*mesh);
        const auto bindPose = bindAnimationPose(*mesh);
        const auto paths = animationSkeletonPaths(*mesh);
        const auto index = [&](const std::string& name) {
            const auto first = std::find(paths.begin(), paths.end(), name);
            if (name.empty() || first == paths.end() || std::find(first + 1, paths.end(), name) != paths.end())
                throw std::invalid_argument("Missing or ambiguous spring bone path: " + name);
            return static_cast<std::size_t>(first - paths.begin());
        };
        std::set<std::size_t> controlled;
        for (auto& chain : chains_) {
            chain.nodes.clear();
            for (const auto& label : chain.paths) chain.nodes.push_back(index(label));
            chain.tails.assign(chain.nodes.size() - 1, {});
            for (std::size_t i = 0; i < chain.tails.size(); ++i) {
                const auto joint = chain.nodes[i], child = chain.nodes[i + 1];
                const auto length = internal::vectorLength(internal::subtract(
                    origin(bindPose.nodeWorldMatrices[child]), origin(bindPose.nodeWorldMatrices[joint])));
                if (!controlled.insert(joint).second || mesh->nodes[joint].usesMatrix ||
                    mesh->nodes[child].parent != static_cast<int>(joint) || length < .001F)
                    throw std::invalid_argument("Invalid spring bone chain topology: " + chain.id);
            }
        }
        const auto hasControlledAncestor = [&](std::size_t node, bool includeSelf) {
            int parent = includeSelf ? static_cast<int>(node) : mesh->nodes[node].parent;
            for (; parent >= 0; parent = mesh->nodes[static_cast<std::size_t>(parent)].parent)
                if (controlled.count(static_cast<std::size_t>(parent))) return true;
            return false;
        };
        for (const auto& chain : chains_)
            if (hasControlledAncestor(chain.nodes.front(), false))
                throw std::invalid_argument("Spring chains must have separate authored anchors");
        for (auto& collider : colliders_) {
            collider.node = index(collider.path);
            if (hasControlledAncestor(collider.node, true))
                throw std::invalid_argument("Spring capsule must follow the authored pose");
        }
        path_ = path;
        mesh_ = std::move(mesh);
        prepared_ = std::move(prepared);
        previousPose_.reset();
        // Precompute strict parent-before-child topological order for all bones
        // needed by spring chains and colliders (and their ancestors).
        activeNodes_.clear();
        std::vector<bool> needed(mesh_->nodes.size(), false);
        const auto markAncestors = [&](std::size_t node) {
            for (int cur = static_cast<int>(node); cur >= 0;) {
                const auto idx = static_cast<std::size_t>(cur);
                if (needed[idx]) break;
                needed[idx] = true;
                cur = mesh_->nodes[idx].parent;
            }
        };
        for (const auto& chain : chains_)
            for (const auto node : chain.nodes) markAncestors(node);
        for (const auto& collider : colliders_) markAncestors(collider.node);
        std::vector<std::uint8_t> visited(mesh_->nodes.size(), 0);
        const auto visit = [&](std::size_t node, auto&& self) -> void {
            if (visited[node]) return;
            visited[node] = 1;
            const int parent = mesh_->nodes[node].parent;
            if (parent >= 0 && needed[static_cast<std::size_t>(parent)])
                self(static_cast<std::size_t>(parent), self);
            activeNodes_.push_back(node);
        };
        for (std::size_t i = 0; i < mesh_->nodes.size(); ++i)
            if (needed[i]) visit(i, visit);
        scratchPose_.local.resize(mesh_->nodes.size());
        scratchPose_.nodeWorldMatrices.resize(mesh_->nodes.size());
    }

    void update(NodeAnimationFrame& frame, const Matrix& model, double delta, bool observe,
                const AssetPose* precomputedAuthored = nullptr) {
        using namespace internal;
        AssetPose authored = precomputedAuthored
            ? *precomputedAuthored
            : samplePresentedAnimationPose(*mesh_, frame, prepared_.get());
        if (!precomputedAuthored && frame.expression)
            authored = applyExpressionPose(*mesh_, authored, *frame.expression, frame.expressionWeight);
        auto overlay = std::make_shared<RuntimeBoneLayer>();
        overlay->authored = frame.expression;
        overlay->authoredWeight = frame.expressionWeight;
        evaluate(authored,*overlay,model,delta,observe);
        auto expression = std::make_shared<ExpressionPose>();
        expression->runtimeBones = std::move(overlay);
        frame.expression = std::move(expression);
        frame.expressionWeight = 1;
    }

    void evaluate(AssetPose& authored, RuntimeBoneLayer& layer, const Matrix& model, double delta, bool observe) {
        using namespace internal;
        const auto changedBasis = [&] {
            const auto direction = [](const Matrix& m) { return normalize(Point{m[0], m[1], m[2]}); };
            return dot(direction(previousModel_), direction(model)) < 0.F;
        };
        const auto anchorJump = [&] {
            return std::any_of(chains_.begin(),chains_.end(),[&](const Chain& chain) {
                const auto root = chain.nodes.front();
                const auto oldPosition = transformPosition(previousModel_,origin(previousPose_->nodeWorldMatrices[root]));
                const auto newPosition = transformPosition(model,origin(authored.nodeWorldMatrices[root]));
                return vectorLength(subtract(oldPosition,newPosition)) > resetDistance_;
            });
        };
        const bool reset = !previousPose_ || delta > springBoneMaximumDelta || changedBasis() || anchorJump() ||
            vectorLength(subtract(origin(previousModel_), origin(model))) > resetDistance_;
        const Matrix identity = scene::identityMatrix();
        observed_ = {};
        unsigned contacts = 0;
        unsigned steps = 0;
        if (reset) {
            clock_ = {};
            stepModel_ = model;
            for (auto& chain : chains_) {
                for (std::size_t i = 0; i < chain.tails.size(); ++i) {
                    const auto tail = origin(authored.nodeWorldMatrices[chain.nodes[i + 1]]);
                    chain.tails[i] = {tail, tail};
                }
            }
        } else {
            steps = clock_.advance(delta, [&](float alpha) {
                blendActiveNodeWorlds(*previousPose_, authored, alpha, scratchPose_);
                Matrix basis{};
                for (std::size_t i = 0; i < basis.size(); ++i)
                    basis[i] = previousModel_[i] + alpha * (model[i] - previousModel_[i]);
                contacts += solve(scratchPose_, multiply(scene::inverseAffine(basis), stepModel_), true, nullptr, nullptr);
                stepModel_ = basis;
            });
        }
        previousPose_ = authored;
        previousModel_ = model;
        if (observe)
            observed_ = {{"steps", steps}, {"reset", reset}, {"integrationContacts", contacts},
                         {"joints", nlohmann::json::array()}};
        const auto transform = reset ? identity : multiply(scene::inverseAffine(model), stepModel_);
        solve(authored, transform, false, &layer, observe ? &observed_["joints"] : nullptr);
        if (reset) {
            // Initialize at the resolved contact position without adding energy.
            for (auto& chain : chains_)
                for (std::size_t i = 0; i < chain.tails.size(); ++i) {
                    const auto tail = origin(authored.nodeWorldMatrices[chain.nodes[i + 1]]);
                    chain.tails[i] = {tail, tail};
                }
        }
    }

    const nlohmann::json& observation() const { return observed_; }
    bool failed = false;

private:
    static Point origin(const Matrix& matrix) { return {matrix[12], matrix[13], matrix[14]}; }

    static std::array<float,4> rotation(const Point& source, const Point& target) {
        using namespace internal;
        const auto a = normalize(source), b = normalize(target);
        const auto d = std::clamp(dot(a,b), -1.F, 1.F);
        if (d < -.999999F) {
            const auto axis = spring_bone::perpendicular(a);
            return {axis[0],axis[1],axis[2],0.F};
        }
        const auto axis = cross(a,b);
        const auto length = std::sqrt(dot(axis,axis) + (1.F+d)*(1.F+d));
        return {axis[0]/length,axis[1]/length,axis[2]/length,(1.F+d)/length};
    }

    static Matrix trsMatrix(const AssetNodePose& local) {
        const auto& q = local.rotation;
        const auto& s = local.scale;
        const auto& t = local.translation;
        const float norm = std::sqrt(q[0]*q[0] + q[1]*q[1] + q[2]*q[2] + q[3]*q[3]);
        const float inv = norm > 1e-12F ? 1.F / norm : 1.F;
        const float x = q[0]*inv, y = q[1]*inv, z = q[2]*inv, w = q[3]*inv;
        const float xx = x*x, yy = y*y, zz = z*z;
        const float xy = x*y, xz = x*z, yz = y*z;
        const float wx = w*x, wy = w*y, wz = w*z;
        return {
            (1.F - 2.F*(yy + zz))*s[0], 2.F*(xy + wz)*s[0],         2.F*(xz - wy)*s[0],         0.F,
            2.F*(xy - wz)*s[1],         (1.F - 2.F*(xx + zz))*s[1], 2.F*(yz + wx)*s[1],         0.F,
            2.F*(xz + wy)*s[2],         2.F*(yz - wx)*s[2],         (1.F - 2.F*(xx + yy))*s[2], 0.F,
            t[0],                       t[1],                       t[2],                       1.F
        };
    }

    void updateChainWorld(AssetPose& pose, const Chain& chain, std::size_t startIndex) const {
        for (std::size_t j = startIndex; j < chain.nodes.size(); ++j) {
            const auto node = chain.nodes[j];
            const auto local = mesh_->nodes[node].usesMatrix ? mesh_->nodes[node].localMatrix : trsMatrix(pose.local[node]);
            const auto parent = mesh_->nodes[node].parent;
            pose.nodeWorldMatrices[node] = parent < 0
                ? local
                : internal::multiply(pose.nodeWorldMatrices[static_cast<std::size_t>(parent)], local);
        }
    }

    static std::array<float,4> slerpRotation(const std::array<float,4>& a, std::array<float,4> b, float w) {
        float d = a[0]*b[0] + a[1]*b[1] + a[2]*b[2] + a[3]*b[3];
        if (d < 0.F) { d = -d; for (float& v : b) v = -v; }
        std::array<float,4> r{};
        if (d > 0.9995F) {
            for (unsigned i = 0; i < 4; ++i) r[i] = a[i]*(1.F - w) + b[i]*w;
        } else {
            const float theta = std::acos(std::clamp(d, -1.F, 1.F));
            const float invSin = 1.F / std::sin(theta);
            const float sa = std::sin((1.F - w)*theta) * invSin;
            const float sb = std::sin(w*theta) * invSin;
            for (unsigned i = 0; i < 4; ++i) r[i] = a[i]*sa + b[i]*sb;
        }
        const float len = std::sqrt(r[0]*r[0] + r[1]*r[1] + r[2]*r[2] + r[3]*r[3]);
        if (len > 1e-12F) for (float& v : r) v /= len;
        return r;
    }

    void blendActiveNodeWorlds(const AssetPose& from, const AssetPose& to, float weight, AssetPose& out) const {
        const float invWeight = 1.F - weight;
        for (const std::size_t node : activeNodes_) {
            const auto& f = from.local[node];
            const auto& t = to.local[node];
            auto& dst = out.local[node];
            for (unsigned axis = 0; axis < 3; ++axis) {
                dst.translation[axis] = f.translation[axis]*invWeight + t.translation[axis]*weight;
                dst.scale[axis] = f.scale[axis]*invWeight + t.scale[axis]*weight;
            }
            dst.rotation = slerpRotation(f.rotation, t.rotation, weight);
            const auto local = mesh_->nodes[node].usesMatrix ? mesh_->nodes[node].localMatrix : trsMatrix(dst);
            const int parent = mesh_->nodes[node].parent;
            out.nodeWorldMatrices[node] = parent < 0
                ? local
                : internal::multiply(out.nodeWorldMatrices[static_cast<std::size_t>(parent)], local);
        }
    }

    unsigned solve(AssetPose& pose, const Matrix& oldToNew, bool integrate,
                   RuntimeBoneLayer* layer, nlohmann::json* observation) {
        using namespace internal;
        volumes_.clear();
        volumes_.reserve(colliders_.size());
        for (const auto& collider : colliders_) {
            const auto& world = pose.nodeWorldMatrices[collider.node];
            const auto basisX = vectorLength({world[0],world[1],world[2]});
            const auto basisY = vectorLength({world[4],world[5],world[6]});
            const auto basisZ = vectorLength({world[8],world[9],world[10]});
            volumes_.push_back({transformPosition(world,collider.local.start),
                transformPosition(world,collider.local.end),collider.local.radius * std::max({basisX,basisY,basisZ})});
        }
        unsigned contacts = 0;
        for (auto& chain : chains_) {
            chainVolumes_.clear();
            chainVolumes_.reserve(chain.colliderIndices.size());
            for (const auto idx : chain.colliderIndices) chainVolumes_.push_back(volumes_[idx]);
            for (std::size_t i = 0; i < chain.tails.size(); ++i) {
                const auto joint = chain.nodes[i], end = chain.nodes[i + 1];
                auto& state = chain.tails[i];
                const auto& settings = chain.settings;
                const auto pivot = origin(pose.nodeWorldMatrices[joint]);
                const auto rest = origin(pose.nodeWorldMatrices[end]);
                if (!(vectorLength(subtract(rest,pivot)) >= .001F))
                    throw std::invalid_argument("Spring bone segment collapsed in the animated pose");
                const auto projected = integrate
                    ? spring_bone::integrate(state,pivot,rest,settings,chainVolumes_,oldToNew)
                    : spring_bone::project(spring_bone::moveIntoFrame(state.current,oldToNew,settings.inertia),
                                          pivot,rest,settings.radius,chainVolumes_);
                contacts += projected.contacts;
                const auto parent = mesh_->nodes[joint].parent;
                const auto inverse = parent < 0 ? scene::identityMatrix() :
                    scene::inverseAffine(pose.nodeWorldMatrices[static_cast<std::size_t>(parent)]);
                const auto start = transformPosition(inverse,pivot);
                const auto delta = rotation(subtract(transformPosition(inverse,rest),start),
                                            subtract(transformPosition(inverse,projected.tail),start));
                auto& local = pose.local[joint].rotation;
                local = quaternionProduct(delta, local);
                updateChainWorld(pose, chain, i);
                if (layer) layer->bones.push_back({joint,mesh_->nodes[joint].name,local});
                if (observation) {
                    const auto actual = origin(pose.nodeWorldMatrices[end]);
                    float clearance = std::numeric_limits<float>::infinity();
                    std::string closest;
                    for (const auto v : chain.colliderIndices) {
                        const float gap = spring_bone::clearance(volumes_[v],actual,settings.radius);
                        if (gap < clearance) {
                            clearance = gap;
                            closest = colliders_[v].path;
                        }
                    }
                    observation->push_back({{"chain",chain.id},{"joint",joint},{"tail",actual},{"nearestCollider",closest},
                        {"clearance",std::isfinite(clearance) ? nlohmann::json(clearance) : nlohmann::json()},
                        {"displacement",vectorLength(subtract(actual,rest))},
                        {"lengthError",std::abs(vectorLength(subtract(actual,pivot)) - vectorLength(subtract(rest,pivot)))},
                        {"contacts",projected.contacts}});
                }
            }
        }
        return contacts;
    }

    std::vector<Chain> chains_;
    std::vector<Collider> colliders_;
    std::vector<std::size_t> activeNodes_;
    AssetPose scratchPose_;
    std::vector<SpringBoneCapsule> volumes_;
    std::vector<SpringBoneCapsule> chainVolumes_;
    std::string path_;
    std::shared_ptr<const LoadedAsset> mesh_;
    std::shared_ptr<const PreparedAssetAnimations> prepared_;
    std::optional<AssetPose> previousPose_;
    Matrix previousModel_{}, stepModel_{};
    SpringBoneClock clock_{};
    float resetDistance_ = .75F;
    nlohmann::json observed_;
};

} // namespace azurerender
