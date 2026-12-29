#include "gameplay/SharedSystems.hpp"
#include "gameplay/SystemConfiguration.hpp"
#include "runtime/GameRuntime.hpp"
#include "runtime/GameUi.hpp"
#include "runtime/SceneServices.hpp"

#include <optional>

namespace azurerender::gameplay {
namespace {
class ViewportInput final : public ISceneService {
public:
    nlohmann::json call(const SceneServiceCall& context, const std::string& operation,
                        const nlohmann::json& request) override {
        if (operation != "pointer" || !request.is_object() || !request.empty())
            throw std::invalid_argument("Expected viewport.pointer with an empty record");
        const auto sample = context.ui ? context.ui->viewportPointer() : GameUi::ViewportPointer{};
        const bool active = sample.valid && context.game.input().focused();
        return {{"x", sample.x}, {"y", sample.y}, {"wheel", sample.wheel}, {"aspect", sample.aspect},
                {"valid", active}, {"down", active && sample.down}};
    }
};

// Node-local, transient endpoint. No UI or script object is retained across ticks.
class ViewportPointerSystem final : public IRuntimeSystem {
public:
    explicit ViewportPointerSystem(const nlohmann::json& config) {
        fields(config, {"node"});
        node_ = text(config, "node");
    }
    void fixedStep(RuntimeSystemContext&) override {}
    void sceneChanged(RuntimeSystemContext& context) override {
        shutdown(context);
        auto& world = context.runtime.world();
        const auto entity = context.runtime.entity(node_);
        if (!world.valid(entity)) return;
        receiver_ = world.handle(entity);
        created_ = !world.tryGet<SceneServices>(entity);
        if (created_) world.addComponent(entity, SceneServices{});
        try {
            registration_ = world.tryGet<SceneServices>(entity)->provide("viewport", std::make_shared<ViewportInput>());
        } catch (...) {
            shutdown(context);
            throw;
        }
    }
    void shutdown(RuntimeSystemContext& context) noexcept override {
        auto& world = context.runtime.world();
        if (receiver_ && world.valid(*receiver_)) {
            if (auto* channels = world.tryGet<SceneServices>(receiver_->entity)) {
                if (registration_) channels->remove(*registration_);
                if (created_ && channels->empty()) world.removeComponent<SceneServices>(receiver_->entity);
            }
        }
        registration_.reset();
        receiver_.reset();
    }
private:
    std::string node_;
    bool created_ = false;
    std::optional<ecs::EntityHandle> receiver_;
    std::optional<SceneServices::Registration> registration_;
};
} // namespace

std::unique_ptr<IRuntimeSystem> viewportPointerSystem(const nlohmann::json& config) {
    return std::make_unique<ViewportPointerSystem>(config);
}
} // namespace azurerender::gameplay
