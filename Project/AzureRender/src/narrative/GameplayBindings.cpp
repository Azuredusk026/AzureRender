#include "GameplayBindings.hpp"

#include <algorithm>
#include <stdexcept>

namespace azurerender::narrative {
namespace {
using Json = nlohmann::json;
void check(bool ok, const std::string& reason) {
    if (!ok) throw std::invalid_argument(reason);
}

void closed(const Json& row,std::initializer_list<std::string_view> allowed) {
    check(row.is_object(),"Expected a gameplay declaration");
    for (const auto& field : row.items())
        check(std::find(allowed.begin(),allowed.end(),field.key()) != allowed.end(),
              "Unknown gameplay declaration field " + field.key());
}

const Json& list(const Json& row,const std::string& key) {
    static const auto empty = Json::array();
    const auto& values = row.contains(key) ? row.at(key) : empty;
    check(values.is_array() && values.size() <= 256,"Invalid gameplay list " + key);
    return values;
}
} // namespace

void GameplayBindings::addEndpoint(const std::string& handler,Endpoint value) {
    check(gameplay::identifier(handler) && endpoints_.emplace(handler,std::move(value)).second,
          "Duplicate or invalid gameplay handler " + handler);
}

void GameplayBindings::addSignal(const Json& row,const NarrativeProgram& program) {
    closed(row,{"id","fields","handler","entry"});
    const auto id = row.at("id").get<std::string>();
    auto fields = gameplay::TypedFields(row.at("fields"),false);
    signals_.declare(id,fields);
    topics_.emplace(id,std::move(fields));
    if (row.contains("entry")) {
        const auto& target = row.at("entry");
        closed(target,{"next","input"});
        entries_.emplace(id,program.entry(target.at("next").get<std::string>(),target.value("input","")));
        signals_.subscribe(id,director);
    }
    if (row.contains("handler"))
        addEndpoint(row.at("handler").get<std::string>(),Endpoint{{},id,{}});
}

void GameplayBindings::Module::checkWrites(const Json& patch) const {
    check(patch.is_object(),"Expected a blackboard patch");
    for (const auto& [name,value] : patch.items())
        check(writes.count(name)!=0,"Module " + id + " cannot write " + name);
}

void GameplayBindings::addModule(const Json& row,const gameplay::TypedFields& fields) {
    closed(row,{"id","node","handlers","publish","subscribe","state","reads","writes"});
    const auto id = row.at("id").get<std::string>();
    const auto node = row.at("node").get<std::string>();
    check(gameplay::identifier(id) && id != director && !modules_.count(id) && modules_.size() < 128,
          "Duplicate or invalid gameplay module " + id);
    check(!node.empty() && node.size() <= 256 && callers_.emplace(node,id).second,
          "A gameplay caller needs one module identity " + node);
    Module module{id,node,{},{},{},gameplay::TypedFields(list(row,"state"))};
    const auto declare = [&](const char* key,std::set<std::string>& names) {
        for (const auto& item : list(row,key)) {
            const auto name = item.get<std::string>();
            fields.at(name);
            check(names.insert(name).second,"Repeated blackboard field " + name);
        }
    };
    declare("reads",module.reads);
    declare("writes",module.writes);
    for (const auto& topic : list(row,"publish")) {
        const auto key = topic.get<std::string>();
        check(topics_.count(key) && module.publish.insert(key).second,"Invalid published topic " + key);
    }
    for (const auto& topic : list(row,"subscribe")) signals_.subscribe(topic.get<std::string>(),id);
    for (const auto& handler : list(row,"handlers"))
        addEndpoint(handler.get<std::string>(),Endpoint{id,{},{}});
    modules_.emplace(id,std::move(module));
}

void GameplayBindings::checkInvocation(const CommandSchema& schema,const Json& parameters,
                                       std::set<std::string>& declared) {
    if (schema.execution == Execution::Stage) return;
    const auto& target = endpoint(schema.handler);
    if (schema.execution == Execution::Await) {
        check(!target.module.empty(),"Await requires a resumable module " + schema.handler);
        return;
    }
    if (target.native) return;
    check(schema.results.entries().empty() && schema.outputs.size()==1,
          "Use await for a script result or a branching handler " + schema.handler);
    if (!target.signal.empty()) {
        topics_.at(target.signal).validate(parameters);
        return;
    }
    if (declared.insert(schema.id).second) {
        calls_.declare(schema.id,schema.parameters);
        calls_.subscribe(schema.id,target.module);
    }
}

GameplayBindings::GameplayBindings(const NarrativeProgram& program,const Json& manifest,
                                   ImmediateHandlers handlers) {
    closed(manifest,{"version","modules","signals"});
    check(manifest.at("version").is_number_integer() && manifest.at("version")==1,"Expected gameplay version 1");
    for (auto& [id,handler] : handlers) {
        check(static_cast<bool>(handler),"Empty native handler " + id);
        addEndpoint(id,Endpoint{{},{},std::move(handler)});
    }
    for (const auto& row : list(manifest,"signals")) addSignal(row,program);
    for (const auto& row : list(manifest,"modules")) addModule(row,*program.fields());
    std::set<std::string> declared;
    const auto accept = [&](const Invocation& action) {
        checkInvocation(program.catalog().at(action.type),action.parameters,declared);
    };
    for (const auto& [id,line] : program.instructions()) {
        if (line.command) accept(*line.command);
        for (const auto& cue : line.cues) accept(cue.action);
    }
}

const GameplayBindings::Module& GameplayBindings::caller(const std::string& node) const {
    const auto it = callers_.find(node);
    if (it == callers_.end()) throw std::invalid_argument("Unregistered gameplay caller " + node);
    return module(it->second);
}

const GameplayBindings::Module& GameplayBindings::module(const std::string& id) const {
    const auto it = modules_.find(id);
    if (it == modules_.end()) throw std::invalid_argument("Unknown gameplay module " + id);
    return it->second;
}

const GameplayBindings::Endpoint& GameplayBindings::endpoint(const std::string& handler) const {
    const auto it = endpoints_.find(handler);
    if (it == endpoints_.end()) throw std::invalid_argument("Unbound gameplay handler " + handler);
    return it->second;
}
void GameplayBindings::validateSource(const std::string& topic,const std::string& source) const {
    if (source==director) {
        check(std::any_of(endpoints_.begin(),endpoints_.end(),
                          [&](const auto& item){return item.second.signal==topic && !topic.empty();}),
              "Unknown narrative publisher " + topic);
    } else check(module(source).publish.count(topic)!=0,"Unauthorized publisher " + source);
}

void GameplayBindings::validatePayload(const std::string& topic,const std::string& source,const Json& fields) const {
    check(entries_.count(topic)!=0,"Unknown narrative interruption " + topic);
    validateSource(topic,source);
    topics_.at(topic).validate(fields);
}
} // namespace azurerender::narrative
