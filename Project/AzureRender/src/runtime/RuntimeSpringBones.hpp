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
        std::vector<std::size_t> nodes;
        std::vector<SpringBoneTail> tails;
        SpringBoneSettings settings;
    };

    struct Collider {
        std::string path;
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
        if (!chains.is_array() || chains.empty() || chains.size() > 8)
            throw std::invalid_argument("Expected one to eight spring bone chains");
        std::set<std::string> names;
        std::size_t count = 0;
        for (const auto& row : chains) {
            Chain chain;
            chain.id = row.at("id").get<std::string>();
            chain.paths = row.at("bones").get<std::vector<std::string>>();
            if (chain.id.empty() || !names.insert(chain.id).second ||
                chain.paths.size() < 2 || chain.paths.size() > 8)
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
            chains_.push_back(std::move(chain));
        }
        if (count > 24) throw std::invalid_argument("Spring bone joint budget exceeded");
        if (!config.contains("colliders")) return;
        const auto& colliders = config.at("colliders");
        if (!colliders.is_array() || colliders.size() > 12)
            throw std::invalid_argument("Spring bone collider budget exceeded");
        for (const auto& row : colliders) {
            Collider collider;
            collider.path = row.at("bone").get<std::string>();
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

    void bind(const std::string& path) {
        if (mesh_ && path == path_) return;
        auto mesh = std::make_shared<const LoadedAsset>(loadGltfAsset(path));
        auto prepared = std::make_unique<PreparedAssetAnimations>(*mesh);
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
    }

    void update(NodeAnimationFrame& frame, const Matrix& model, double delta, bool observe) {
        using namespace internal;
        auto authored = samplePresentedAnimationPose(*mesh_, frame, prepared_.get());
        if (frame.expression) authored = applyExpressionPose(*mesh_, authored, *frame.expression, frame.expressionWeight);
        const auto changedBasis = [&] {
            const auto direction = [](const Matrix& m) { return normalize(Point{m[0], m[1], m[2]}); };
            return dot(direction(previousModel_), direction(model)) < 0.F;
        };
        const bool reset = !previousPose_ || delta > springBoneMaximumDelta || changedBasis() ||
            vectorLength(subtract(origin(previousModel_), origin(model))) > resetDistance_;
        auto overlay = std::make_shared<RuntimeBoneLayer>();
        overlay->authored = frame.expression;
        overlay->authoredWeight = frame.expressionWeight;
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
                auto pose = blendAnimationPoses(*mesh_, *previousPose_, authored, alpha);
                Matrix basis{};
                for (std::size_t i = 0; i < basis.size(); ++i)
                    basis[i] = previousModel_[i] + alpha * (model[i] - previousModel_[i]);
                contacts += solve(pose, multiply(scene::inverseAffine(basis), stepModel_), true, nullptr, nullptr);
                stepModel_ = basis;
            });
        }
        previousPose_ = authored;
        previousModel_ = model;
        if (observe)
            observed_ = {{"steps", steps}, {"reset", reset}, {"integrationContacts", contacts},
                         {"joints", nlohmann::json::array()}};
        const auto transform = reset ? identity : multiply(scene::inverseAffine(model), stepModel_);
        solve(authored, transform, false, overlay.get(), observe ? &observed_["joints"] : nullptr);
        if (reset) {
            // Initialize at the resolved contact position without adding energy.
            for (auto& chain : chains_)
                for (std::size_t i = 0; i < chain.tails.size(); ++i) {
                    const auto tail = origin(authored.nodeWorldMatrices[chain.nodes[i + 1]]);
                    chain.tails[i] = {tail, tail};
                }
        }
        auto expression = std::make_shared<ExpressionPose>();
        expression->runtimeBones = std::move(overlay);
        frame.expression = std::move(expression);
        frame.expressionWeight = 1;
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

    unsigned solve(AssetPose& pose, const Matrix& oldToNew, bool integrate,
                   RuntimeBoneLayer* layer, nlohmann::json* observation) {
        using namespace internal;
        std::vector<SpringBoneCapsule> volumes;
        volumes.reserve(colliders_.size());
        for (const auto& collider : colliders_) {
            const auto& world = pose.nodeWorldMatrices[collider.node];
            const auto basisX = vectorLength({world[0],world[1],world[2]});
            const auto basisY = vectorLength({world[4],world[5],world[6]});
            const auto basisZ = vectorLength({world[8],world[9],world[10]});
            volumes.push_back({transformPosition(world,collider.local.start),
                transformPosition(world,collider.local.end),collider.local.radius * std::max({basisX,basisY,basisZ})});
        }
        unsigned contacts = 0;
        for (auto& chain : chains_) {
            for (std::size_t i = 0; i < chain.tails.size(); ++i) {
                const auto joint = chain.nodes[i], end = chain.nodes[i + 1];
                auto& state = chain.tails[i];
                const auto& settings = chain.settings;
                const auto pivot = origin(pose.nodeWorldMatrices[joint]);
                const auto rest = origin(pose.nodeWorldMatrices[end]);
                if (!(vectorLength(subtract(rest,pivot)) >= .001F))
                    throw std::invalid_argument("Spring bone segment collapsed in the animated pose");
                const auto projected = integrate
                    ? spring_bone::integrate(state,pivot,rest,settings,volumes,oldToNew)
                    : spring_bone::project(spring_bone::moveIntoFrame(state.current,oldToNew,settings.inertia),
                                          pivot,rest,settings.radius,volumes);
                contacts += projected.contacts;
                const auto parent = mesh_->nodes[joint].parent;
                const auto inverse = parent < 0 ? scene::identityMatrix() :
                    scene::inverseAffine(pose.nodeWorldMatrices[static_cast<std::size_t>(parent)]);
                const auto start = transformPosition(inverse,pivot);
                const auto delta = rotation(subtract(transformPosition(inverse,rest),start),
                                            subtract(transformPosition(inverse,projected.tail),start));
                auto& local = pose.local[joint].rotation;
                local = quaternionProduct(delta, local);
                resolveAssetPose(*mesh_,pose);
                if (layer) layer->bones.push_back({joint,mesh_->nodes[joint].name,local});
                if (observation) {
                    const auto actual = origin(pose.nodeWorldMatrices[end]);
                    float clearance = std::numeric_limits<float>::infinity();
                    std::string closest;
                    for (std::size_t v = 0; v < volumes.size(); ++v) {
                        const float gap = spring_bone::clearance(volumes[v],actual,settings.radius);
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
    std::string path_;
    std::shared_ptr<const LoadedAsset> mesh_;
    std::unique_ptr<PreparedAssetAnimations> prepared_;
    std::optional<AssetPose> previousPose_;
    Matrix previousModel_{}, stepModel_{};
    SpringBoneClock clock_{};
    float resetDistance_ = .75F;
    nlohmann::json observed_;
};

} // namespace azurerender
