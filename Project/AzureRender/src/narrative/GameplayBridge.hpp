#pragma once

#include "GameplayBindings.hpp"

namespace azurerender::narrative {

struct PlayerInput {
    double seconds = 0;
    bool advance = false;
    std::string choice;
};

// One bridge per director. Methods are called from the game thread. The
// bridge never calls a script from another script's update or changes levels.
class GameplayBridge final {
public:
    using Json = nlohmann::json;
    GameplayBridge(std::shared_ptr<const NarrativeProgram> program,const Json& manifest,
                   ImmediateHandlers handlers = {},const std::string& start = {},double seconds = 0);
    GameplayBridge(const GameplayBridge&) = delete;
    GameplayBridge& operator=(const GameplayBridge&) = delete;
    GameplayBridge(GameplayBridge&&) = default;
    GameplayBridge& operator=(GameplayBridge&&) = default;
    const GameplayBindings& bindings() const noexcept { return *bindings_; }
    const NarrativeExecutor& player() const noexcept { return player_; }
    const gameplay::Blackboard& blackboard() const noexcept { return player_.blackboard(); }
    const Json& read(const std::string& module,const std::string& key) const;
    Json values(const std::string& module) const;
    void write(const std::string& module,const Json& patch);

    void step(const PlayerInput&);
    Json poll(const std::string& module) const;
    void progress(const std::string& module,const std::string& ticket,Json state);
    void complete(const std::string& module,const std::string& ticket,CommandResult);
    std::optional<gameplay::Signal> takeInvocation(const std::string& module);
    void publish(const std::string& module,const std::string& topic,Json fields);
    std::optional<gameplay::Signal> receive(const std::string& module);

    Json save() const;
    void restore(const Json&);
private:
    struct Suspension {
        std::string module,ticket;
        Json state;
        std::optional<CommandResult> reply;
        bool retry = false;
    };
    using Pending = std::map<std::uint64_t,Suspension>;
    NarrativeExecutor player_;
    std::shared_ptr<const GameplayBindings> bindings_;
    gameplay::SignalBus signals_, calls_;
    Pending pending_;
    [[nodiscard]] bool tryInvoke(const Request&);
    static constexpr std::size_t MaxInvocations = 64;
    std::size_t drain(std::size_t remaining = MaxInvocations);
    bool dispatchSignal();
    Suspension suspend(const Request&) const;
    std::size_t locate(const std::string& module,const std::string& ticket) const;
    static void validate(const NarrativeExecutor&,const Request&,const CommandResult&);
};
} // namespace azurerender::narrative
