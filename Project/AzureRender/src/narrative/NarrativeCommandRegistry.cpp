#include "NarrativeCommandRegistry.hpp"

#include <algorithm>
#include <charconv>
#include <set>
#include <stdexcept>

namespace azurerender::narrative {
namespace {
using Json = nlohmann::json;

void require(bool condition, const std::string& message) {
    if (!condition) throw std::invalid_argument(message);
}

void closed(const Json& row, std::initializer_list<std::string_view> keys) {
    require(row.is_object(), "Expected a command descriptor");
    for (const auto& field : row.items())
        require(std::find(keys.begin(),keys.end(),field.key()) != keys.end(),
                "Unexpected command descriptor key: " + field.key());
}

std::string label(std::string text) {
    require(!text.empty() && text.size() <= 128 && text.find('\0') == text.npos, "Invalid command label");
    return text;
}

std::vector<Port> ports(const Json& rows) {
    require(rows.is_array() && !rows.empty() && rows.size() <= 32, "Expected 1 to 32 ports");
    std::vector<Port> result;
    std::set<std::string> seen;
    for (const auto& row : rows) {
        closed(row,{"id","label"});
        const auto id = row.at("id").get<std::string>();
        require(gameplay::identifier(id) && seen.insert(id).second, "Invalid or duplicate port: " + id);
        result.push_back({id,label(row.value("label",id))});
    }
    return result;
}

const Port& findPort(const std::vector<Port>& list, const std::string& name, const std::string& owner) {
    const auto found = std::find_if(list.begin(),list.end(),[&](const auto& port){ return port.id == name; });
    require(found != list.end(), "Unknown port " + name + " on " + owner);
    return *found;
}

std::uint32_t color(const std::string& text) {
    require(text.size() == 7 && text.front() == '#', "Expected a #RRGGBB color");
    std::uint32_t rgb = 0;
    const auto end = text.data()+text.size();
    const auto result = std::from_chars(text.data()+1,end,rgb,16);
    require(result.ec == std::errc{} && result.ptr == end, "Invalid command color");
    return rgb;
}

CommandSchema parse(const Json& item) {
    static const std::map<std::string,Execution> modes{
        {"invoke",Execution::Invoke},{"await",Execution::Await},{"stage",Execution::Stage}};
    closed(item,{"id","title","category","handler","color","execution","timeline",
                 "inputs","outputs","parameters","results"});
    CommandSchema command;
    command.id = item.at("id").get<std::string>();
    command.handler = item.at("handler").get<std::string>();
    require(gameplay::identifier(command.id) && gameplay::identifier(command.handler), "Invalid command id or handler");
    command.title = label(item.value("title",command.id));
    command.category = label(item.at("category").get<std::string>());
    command.rgb = color(item.at("color").get<std::string>());
    const auto mode = modes.find(item.at("execution").get<std::string>());
    require(mode != modes.end(), "Unknown execution mode for " + command.id);
    command.execution = mode->second;
    require(!item.contains("timeline") || item.at("timeline").is_boolean(), "Expected a timeline flag");
    command.timeline = item.value("timeline",false);
    command.inputs = ports(item.at("inputs"));
    command.outputs = ports(item.at("outputs"));
    command.parameters = gameplay::TypedFields(item.at("parameters"));
    if (item.contains("results")) command.results = gameplay::TypedFields(item.at("results"),false);
    // A cue cannot control the playback cursor, suspend or produce a result.
    if (command.timeline || command.execution == Execution::Stage)
        require(command.execution != Execution::Await && command.outputs.size() == 1 &&
                command.results.entries().empty(), "Ambiguous stage or timeline command " + command.id);
    return command;
}
} // namespace

const Port& CommandSchema::input(const std::string& port) const { return findPort(inputs,port,id); }
const Port& CommandSchema::output(const std::string& port) const { return findPort(outputs,port,id); }

NarrativeCommandRegistry::NarrativeCommandRegistry(const Json& manifest) {
    closed(manifest,{"version","commands"});
    require(manifest.at("version").is_number_integer() && manifest.at("version") == 1 &&
            manifest.at("commands").is_array(), "Expected a version 1 command manifest");
    for (const auto& item : manifest.at("commands")) add(item);
}

void NarrativeCommandRegistry::add(const Json& descriptor) {
    require(entries_.size() < 256, "Command limit exceeded");
    auto schema = parse(descriptor);
    const auto id = schema.id;
    require(!entries_.count(id), "Duplicate command: " + id);
    descriptors_.push_back(descriptor);
    try {
        entries_.emplace(id,std::move(schema));
    } catch (...) {
        descriptors_.erase(descriptors_.end()-1);
        throw;
    }
}

const CommandSchema& NarrativeCommandRegistry::at(const std::string& id) const {
    const auto it = entries_.find(id);
    if (it == entries_.end()) throw std::invalid_argument("Unknown narrative command: " + id);
    return it->second;
}
} // namespace azurerender::narrative
