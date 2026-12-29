#include "NarrativeRuntime.hpp"
#include "NarrativeService.hpp"
#include "GameplayServices.hpp"
#include "runtime/SystemRegistry.hpp"

#include <set>
#include <stdexcept>

namespace azurerender::narrative {
namespace {
class NarrativeSystem final : public IRuntimeSystem {
public:
    NarrativeSystem(const nlohmann::json& config,std::shared_ptr<const PresentationBindings> bindings,
                    std::shared_ptr<const ImmediateHandlers> handlers)
        : bindings_(std::move(bindings)), handlers_(std::move(handlers)) {
        const auto& nodes = config.at("nodes");
        if (!config.is_object() || config.size()!=1 || !nodes.is_array() || nodes.empty() || nodes.size()>128)
            throw std::invalid_argument("Expected a list of scene directors");
        for (const auto& node : nodes) {
            const auto name = node.get<std::string>();
            if (name.empty() || name.size()>256 || !nodes_.insert(name).second)
                throw std::invalid_argument("Invalid or duplicate director binding");
        }
    }

    void fixedStep(RuntimeSystemContext&) override {}

    void sceneChanged(RuntimeSystemContext& context) override {
        shutdown(context);
        auto& world = context.runtime.world();
        try {
            for (const auto& node : nodes_) {
                const auto entity = context.runtime.entity(node);
                if (!world.valid(entity)) continue; // A project may have scenes without directors.
                auto service = std::make_shared<NarrativeService>(bindings_,handlers_);
                auto endpoints = gameplayServices(service);
                mounts_.push_back({world.handle(entity),!world.tryGet<SceneServices>(entity),{}});
                auto& mount = mounts_.back();
                if (mount.created) world.addComponent(entity,SceneServices{});
                auto& channels = *world.tryGet<SceneServices>(entity);
                mount.registrations.reserve(1+endpoints.size());
                mount.registrations.push_back(channels.provide("narrative",service));
                for (auto& [key,handler] : endpoints)
                    mount.registrations.push_back(channels.provide(key,std::move(handler)));
            }
        } catch (...) {
            shutdown(context);
            throw;
        }
    }

    void shutdown(RuntimeSystemContext& context) noexcept override {
        auto& world = context.runtime.world();
        for (const auto& mount : mounts_) {
            const auto entity = mount.handle.entity;
            if (!world.valid(mount.handle)) continue;
            if (auto* channels = world.tryGet<SceneServices>(entity)) {
                for (auto it=mount.registrations.rbegin(); it!=mount.registrations.rend(); ++it)
                    channels->remove(*it);
                if (mount.created && channels->empty()) world.removeComponent<SceneServices>(entity);
            }
        }
        mounts_.clear();
    }
private:
    struct Mount {
        ecs::EntityHandle handle;
        bool created;
        std::vector<SceneServices::Registration> registrations;
    };
    std::shared_ptr<const PresentationBindings> bindings_;
    std::shared_ptr<const ImmediateHandlers> handlers_;
    std::set<std::string> nodes_;
    std::vector<Mount> mounts_;
};
} // namespace

void registerRuntime(SystemRegistry& systems, PresentationBindings bindings, ImmediateHandlers handlers) {
    auto native = std::make_shared<const ImmediateHandlers>(std::move(handlers));
    auto factory = std::make_shared<const PresentationBindings>(std::move(bindings));
    systems.add("narrative",[factory,native](const nlohmann::json& config) {
        return std::make_unique<NarrativeSystem>(config,factory,native);
    });
}
} // namespace azurerender::narrative
