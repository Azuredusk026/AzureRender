#pragma once

#include "NarrativeExecutor.hpp"
#include "gameplay/contracts/SignalBus.hpp"

#include <functional>
#include <set>

namespace azurerender::narrative {

struct CommandResult {
    std::string output;
    nlohmann::json fields = nlohmann::json::object();
    nlohmann::json writes = nlohmann::json::object();
};

// Native handlers return data. The interpreter owns the only commit point.
// Script callbacks use queued invokes or resumable awaits instead of re-entry.
using ImmediateHandler = std::function<CommandResult(const Request&,const gameplay::Blackboard&)>;
using ImmediateHandlers = std::map<std::string,ImmediateHandler>;

class GameplayBindings final {
public:
    using Json = nlohmann::json;
    struct Module {
        std::string id;
        std::string node;
        std::set<std::string> publish, reads, writes;
        void checkWrites(const Json& patch) const;
        gameplay::TypedFields state;
    };
    struct Endpoint {
        std::string module, signal;
        ImmediateHandler native;
    };

    GameplayBindings(const NarrativeProgram&,const Json& manifest,ImmediateHandlers handlers = {});
    const Module& module(const std::string& id) const;
    const Module& caller(const std::string& node) const;
    const Endpoint& endpoint(const std::string& handler) const;
    void validateSource(const std::string& topic,const std::string& source) const;
    void validatePayload(const std::string& topic,const std::string& source,const Json& fields) const;
    const auto& modules() const noexcept { return modules_; }
    const auto& entries() const noexcept { return entries_; }
    gameplay::SignalBus signals() const { return signals_; }
    gameplay::SignalBus calls() const { return calls_; }
    static constexpr const char* director = "narrative";
private:
    std::map<std::string,Module> modules_;
    std::map<std::string,std::string> callers_;
    std::map<std::string,Endpoint> endpoints_;
    std::map<std::string,Destination> entries_;
    gameplay::SignalBus signals_, calls_;
    std::map<std::string,gameplay::TypedFields> topics_;
    void addEndpoint(const std::string&,Endpoint);
    void addSignal(const Json&,const NarrativeProgram&);
    void addModule(const Json&,const gameplay::TypedFields&);
    void checkInvocation(const CommandSchema&,const Json&,std::set<std::string>&);
};

} // namespace azurerender::narrative
