#pragma once

#include "ecs/World.hpp"
#include <functional>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>

namespace azurerender {
class RuntimeLifecycle;
class GameRuntime;
class GameUi;
class ProjectSaveStore;
class PresentationRuntime;

// Valid for the duration of one synchronous call on the game thread.
// Neither the UI nor the script environment is part of a service's lifetime.
struct SceneServiceCall {
    RuntimeLifecycle& runtime;
    GameRuntime& game;
    ecs::EntityHandle caller, receiver;
    GameUi* ui;
    ProjectSaveStore* saves;
    PresentationRuntime* presentation;
    const std::function<nlohmann::json()>& readTables;
};

class ISceneService {
public:
    virtual ~ISceneService() = default;
    virtual nlohmann::json call(const SceneServiceCall& context, const std::string& operation,
                                const nlohmann::json& request) = 0;
};

// Transient component. A scene swap drops the whole directory and invalidates
// handles held by scripts. Each instance may export independent capabilities.
class SceneServices final {
    struct Entry { std::shared_ptr<ISceneService> service; };
public:
    bool empty() const noexcept { return services_.empty(); }
    struct Registration {
        std::string channel;
        std::weak_ptr<const Entry> binding;
    };
    Registration provide(const std::string& channel, std::shared_ptr<ISceneService> service) {
        auto entry = std::make_shared<Entry>(Entry{std::move(service)});
        Registration result{channel,entry};
        if (channel.empty() || channel.size()>96 || channel.find('\0')!=channel.npos || !entry->service ||
            !services_.emplace(channel,std::move(entry)).second)
            throw std::invalid_argument("Invalid or duplicate scene service: " + channel);
        return result;
    }
    std::shared_ptr<ISceneService> get(const std::string& channel) const {
        const auto found = services_.find(channel);
        if (found == services_.end()) throw std::invalid_argument("Unknown scene service: " + channel);
        return found->second->service;
    }
    // A retired provider cannot unmount a newer service registered at the same address.
    void remove(const Registration& delivery) noexcept {
        const auto found = services_.find(delivery.channel);
        if (found!=services_.end() && found->second==delivery.binding.lock()) services_.erase(found);
    }
private:
    std::map<std::string,std::shared_ptr<Entry>> services_;
};
} // namespace azurerender
