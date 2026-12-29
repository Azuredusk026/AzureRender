#include "NarrativeProgram.hpp"
#include "NarrativeFlow.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

namespace azurerender::narrative {
namespace {
using Json = nlohmann::json;

void require(bool ok, const std::string& message) {
    if (!ok) throw std::invalid_argument(message);
}

void allowedFields(const Json& row, std::initializer_list<const char*> allowed) {
    require(row.is_object(),"Expected a narrative record");
    for (const auto& field : row.items())
        if (std::find(allowed.begin(),allowed.end(),field.key())==allowed.end())
            throw std::invalid_argument("Unexpected narrative field " + field.key());
}

std::string label(std::string text, std::size_t max = 256, bool empty = false) {
    require((empty || !text.empty()) && text.size() <= max && text.find('\0') == text.npos,
            "Invalid narrative label");
    return text;
}

std::shared_ptr<const gameplay::TypedFields> variableSchema(const Json& graph) {
    const auto defaults = graph.value("variables",Json::object());
    require(defaults.is_object(), "Expected initial variables");
    const auto types = graph.value("variableTypes",Json::object());
    require(types.is_object(), "Expected variable constraints");
    for (const auto& [key,value] : types.items())
        require(defaults.contains(key) && value.is_object() && !value.contains("id") && !value.contains("default"),
                "Invalid variable declaration " + key);
    auto fields = Json::array();
    for (const auto& [key,value] : defaults.items()) {
        auto field = types.value(key,Json::object());
        if (!field.contains("type"))
            field["type"] = value.is_boolean() ? "boolean" : value.is_number() ? "number" : "string";
        field["id"] = key;
        field["default"] = value;
        fields.push_back(std::move(field));
    }
    return std::make_shared<const gameplay::TypedFields>(fields);
}

Invocation invocation(const Json& command) {
    return {command.at("type").get<std::string>(),command.at("params")};
}

Destination destination(const Json& row, const NarrativeProgram& program) {
    require(!row.contains("link"), "A local edge cannot also leave the current scene");
    return program.entry(row.at("next").get<std::string>(),row.value("input",""));
}

void compileLine(Instruction& line, const Json& source, const Json& story, const NarrativeProgram& program) {
    allowedFields(source,{"id","speaker","speakerActor","text","duration","next","input","choices","set","ending","cues"});
    require(!source.contains("speaker") || !source.contains("speakerActor"),"Ambiguous speaker on " + line.id);
    const auto& fields = *program.fields();
    line.changes = assignments(source,fields);
    line.ending = source.value("ending",false);
    line.text = label(source.at("text").get<std::string>(),65536,true);
    line.speaker = label(source.value("speaker",""),256,true);
    if (source.contains("speakerActor")) {
        const auto& actor = story.at("cast").at(source.at("speakerActor").get<std::string>());
        line.speaker = label(actor.at("name").get<std::string>(),256,true);
    }
    line.duration = source.at("duration").get<double>();
    require(source.at("duration").is_number() && std::isfinite(line.duration) &&
            line.duration >= 0 && line.duration <= 86400,"Invalid duration on " + line.id);
    if (source.contains("next")) line.next = destination(source,program);
    if (source.contains("choices")) {
        const auto& rows = source.at("choices");
        require(rows.is_array() && rows.size() <= 512, "Invalid narrative choice list");
        std::set<std::string> ids;
        for (const auto& row : rows) {
            allowedFields(row,{"id","text","when","set","next","input"});
            auto id = row.value("id",std::to_string(ids.size()+1));
            require(gameplay::identifier(id) && ids.insert(id).second, "Invalid or repeated choice id");
            line.choices.push_back({std::move(id),label(row.at("text").get<std::string>(),4096),
                conditions(row,fields),assignments(row,fields),destination(row,program)});
        }
    }
    const bool noExit = !line.next && line.choices.empty();
    require(line.ending ? noExit : (!noExit || !program.playable()), "Ambiguous or missing continuation on " + line.id);
    if (source.contains("cues")) {
        for (const auto& row : source.at("cues")) {
            line.cues.push_back({row.at("id").get<std::string>(),row.at("time").get<double>(),invocation(row)});
            line.duration = std::max(line.duration,line.cues.back().time);
        }
    }
}
} // namespace

NarrativeProgram::NarrativeProgram(const Json& graph, Catalog catalog, Mode mode)
    : id_(label(graph.at("id").get<std::string>())), catalog_(std::move(catalog)),
      playable_(mode == Mode::Playback), fields_(variableSchema(graph)) {
    require(catalog_ && graph.at("storyVersion").is_number_integer() && graph.at("storyVersion") == 2,
            "Expected a version 2 graph and a command catalog");
    allowedFields(graph,{"storyVersion","id","revision","start","nodes","variables","variableTypes","chapters",
                         "cast","charactersPerSecond","choiceSlots","preview"});
    const auto& revision = graph.at("revision");
    require(revision.is_number_integer() && revision > 0 && revision <= 2147483647, "Invalid revision");
    revision_ = revision.get<std::uint32_t>();
    validateCommands(graph,*catalog_);
    const auto& nodes = graph.at("nodes");
    for (const auto& source : nodes) {
        const auto id = label(source.at("id").get<std::string>());
        auto& node = instructions_[id];
        node.id = id;
        if (source.contains("command")) node.command = invocation(source.at("command"));
    }
    start_ = entry(graph.at("start").get<std::string>());
    for (const auto& source : nodes) {
        auto& node = instructions_.at(source.at("id").get<std::string>());
        if (node.command) {
            for (const auto& [port,target] : source.at("command").at("routes").items())
                node.routes.emplace(port,destination(target,*this));
        } else compileLine(node,source,graph,*this);
    }
    if (playable_) {
        const auto issues = inspectAutomaticFlow(*this);
        if (!issues.empty())
            throw std::invalid_argument("Node " + issues.front().node + ": " + issues.front().message);
    }
}

const Instruction& NarrativeProgram::instruction(const std::string& id) const {
    const auto it = instructions_.find(id);
    if (it == instructions_.end()) throw std::invalid_argument("Unknown narrative node: " + id);
    return it->second;
}

Destination NarrativeProgram::entry(const std::string& node, const std::string& input) const {
    const auto& step = instruction(node);
    if (step.command) {
        const auto& schema = catalog_->at(step.command->type);
        return {node,input.empty() ? schema.inputs.front().id : schema.input(input).id};
    }
    require(input.empty() || input == "in", "Unknown narrative input " + input);
    return {node,"in"};
}
} // namespace azurerender::narrative
