#include "CommandValidation.hpp"
#include "NarrativeCommandRegistry.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

namespace azurerender::narrative {
namespace {
using Json = nlohmann::json;
using Targets = std::map<std::string,const CommandSchema*>;

void require(bool condition, const std::string& why) {
    if (!condition) throw std::invalid_argument(why);
}

void checkInput(const Json& route, const Targets& targets) {
    if (!route.contains("input")) return;
    const auto destination = route.at("next").get<std::string>();
    const auto input = route.at("input").get<std::string>();
    auto target = targets.find(destination);
    require(target != targets.end(), "Missing command destination: " + destination);
    if (target->second) target->second->input(input);
    else require(input == "in", "Unknown dialogue input on " + destination);
}

void checkCall(const Json& node, const CommandSchema& schema, const Targets& targets) {
    const auto& call = node.at("command");
    require(call.is_object() && call.size() == 3, "Expected type, params and routes");
    require(node.is_object() && node.size() == 2, "A command node contains only id and command");
    schema.parameters.validate(call.at("params"));
    const auto& routes = call.at("routes");
    require(routes.is_object() && routes.size() == schema.outputs.size(), "Every output needs one route");
    for (const auto& port : schema.outputs) {
        require(routes.contains(port.id), "Missing output: " + port.id);
        const auto& route = routes.at(port.id);
        require(route.is_object() && route.size() == 2, "Expected next and input on " + port.id);
        require(route.contains("input"), "Explicit input is required on " + port.id);
        checkInput(route,targets);
    }
}

void checkCues(const Json& cues, const NarrativeCommandRegistry& registry) {
    require(cues.is_array() && cues.size() <= 512, "Expected up to 512 timeline commands");
    std::set<std::string> ids;
    double previous = 0;
    for (const auto& cue : cues) {
        require(cue.is_object() && cue.size() == 4, "Expected id, time, type and params");
        const auto id = cue.at("id").get<std::string>();
        require(gameplay::identifier(id) && ids.insert(id).second, "Invalid or duplicate cue: " + id);
        const auto& schema = registry.at(cue.at("type").get<std::string>());
        require(schema.timeline, "Command is not a timeline action: " + schema.id);
        schema.parameters.validate(cue.at("params"));
        require(cue.at("time").is_number(), "Expected numeric time on " + id);
        const auto time = cue.at("time").get<double>();
        require(std::isfinite(time) && time >= previous && time <= 86400, "Unordered or invalid cue time: " + id);
        previous = time;
    }
}

const CommandSchema* schemaOf(const Json& node, const NarrativeCommandRegistry& registry) {
    if (!node.contains("command")) return nullptr;
    return &registry.at(node.at("command").at("type").get_ref<const std::string&>());
}
} // namespace

std::string defaultInput(const Json& node, const NarrativeCommandRegistry& registry) {
    const auto* schema = schemaOf(node,registry);
    return schema ? schema->inputs.front().id : "in";
}

std::vector<CommandIssue> inspectCommands(const Json& graph, const NarrativeCommandRegistry& registry) {
    const auto& nodes = graph.at("nodes");
    require(nodes.is_array() && nodes.size() <= 4096, "Invalid narrative node table");
    Targets targets;
    std::vector<CommandIssue> issues;
    for (const auto& node : nodes) {
        const auto& id = node.at("id").get_ref<const std::string&>();
        require(!id.empty() && targets.emplace(id,nullptr).second, "Duplicate or empty node: " + id);
        try { targets.at(id) = schemaOf(node,registry); }
        catch (const std::exception& ex) { issues.push_back({id,"command.type",ex.what()}); }
    }
    for (const auto& node : nodes) {
        const auto& id = node.at("id").get_ref<const std::string&>();
        const char* field = "command";
        try {
            if (const auto* schema = targets.at(id)) checkCall(node,*schema,targets);
            field = "input";
            checkInput(node,targets);
            if (node.contains("choices"))
                for (const auto& choice : node.at("choices")) checkInput(choice,targets);
            field = "cues";
            if (node.contains("cues")) checkCues(node.at("cues"),registry);
        } catch (const std::exception& ex) {
            issues.push_back({id,field,ex.what()});
        }
    }
    return issues;
}

void validateCommands(const Json& graph, const NarrativeCommandRegistry& registry) {
    const auto issues=inspectCommands(graph,registry);
    if (issues.empty()) return;
    const auto& first=issues.front();
    throw std::invalid_argument("Node " + first.node + ", " + first.field + ": " + first.message);
}
} // namespace azurerender::narrative
