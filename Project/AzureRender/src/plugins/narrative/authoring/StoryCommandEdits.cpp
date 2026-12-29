#include "StoryCommandEdits.hpp"
#include "StoryAuthoring.hpp"
#include "StorySourceSession.hpp"
#include "plugins/narrative/NarrativeDocument.hpp"
#include "narrative/CommandValidation.hpp"
#include "narrative/NarrativeCommandRegistry.hpp"

#include <stdexcept>
#include <vector>

namespace azurerender::story {
namespace {
using Json = nlohmann::json;
using Registry = narrative::NarrativeCommandRegistry;

void check(bool ok, const char* message) {
    if (!ok) throw std::invalid_argument(message);
}

void setTarget(Json& row, const std::string& next, const std::string& input) {
    row["next"] = next;
    row["input"] = input;
    row.erase("link");
}

// Borrow edges from one private edit candidate. Keep implicit entry
// points separate: they store a node ID but cannot encode a named input.
struct Incoming {
    std::vector<Json*> lines, commands, entries;
    bool empty() const { return lines.empty() && commands.empty() && entries.empty(); }
    void connect(const std::string& id, const std::string& input, bool command) const {
        for (auto* row : commands) setTarget(*row,id,input);
        for (auto* row : lines) {
            setTarget(*row,id,input);
            if (!command) row->erase("input");
        }
        for (auto* entry : entries) *entry=id;
    }
};

Incoming incoming(Json& doc, const std::string& id, bool excludeSelf) {
    Incoming edges;
    const auto line = [&](Json& edge) {
        if (edge.value("next","")==id) edges.lines.push_back(&edge);
    };
    const auto entry = [&](Json& row,const char* field) {
        if (row.value(field,"")==id) edges.entries.push_back(&row.at(field));
    };
    for (auto& row : doc.at("nodes")) {
        if (excludeSelf && row.at("id")==id) continue;
        line(row);
        if (row.contains("choices")) for (auto& edge : row.at("choices")) line(edge);
        if (row.contains("command")) for (auto& edge : row.at("command").at("routes"))
            if (edge.at("next")==id) edges.commands.push_back(&edge);
    }
    entry(doc,"start");
    if (doc.contains("links")) for (auto& link : doc.at("links")) entry(link,"resume");
    if (doc.contains("hotspots")) for (auto& area : doc.at("hotspots")) entry(area,"node");
    return edges;
}

Json& outlet(Json& node, const Json& args, const Registry& catalog) {
    if (node.contains("command")) {
        check(!args.contains("choice"),"Control nodes use a named output");
        auto& call = node.at("command");
        const auto& type = catalog.at(call.at("type"));
        return call.at("routes").at(type.output(args.value("output",type.outputs.front().id)).id);
    }
    check(!args.contains("output"),"Named output requires a command");
    if (args.contains("choice")) return node.at("choices").at(args.at("choice").get<std::size_t>());
    return node;
}

void insert(EditorSession& host, Json& doc, const Json& args) {
    const auto& catalog = narrative::source(host).commands();
    const auto& schema = catalog.at(args.at("type"));
    const auto id = args.at("id").get<std::string>();
    const auto anchor = args.at("node").get<std::string>();
    check(gameplay::identifier(id),"Invalid command node id");
    auto& source = nodeById(doc,anchor);
    auto& route = outlet(source,args,catalog);
    const auto& input = schema.inputs.front().id;
    Json previous;
    const bool before = !route.contains("next");
    if (before) {
        check(!args.contains("choice"),"Choose a local edge to splice");
        previous = {{"next",anchor},{"input","in"}};
        incoming(doc,anchor,false).connect(id,input,true);
    } else {
        const auto next = route.at("next").get<std::string>();
        previous = {{"next",next},{"input",route.value("input",narrative::defaultInput(nodeById(doc,next),catalog))}};
        setTarget(route,id,input);
    }
    auto branches = Json::object();
    for (const auto& output : schema.outputs) branches[output.id] = previous;
    auto values = args.value("params",schema.parameters.defaults());
    schema.parameters.validate(values);
    Json call{{"type",schema.id},{"routes",std::move(branches)},{"params",std::move(values)}};
    insertRow(doc,{{"after",anchor},{"beforeAnchor",before}},{{"id",id},{"command",std::move(call)}});
}

void parameters(EditorSession& host, Json& doc, const Json& args) {
    auto& call = nodeById(doc,args.at("node")).at("command");
    check(call.at("type") == args.at("type") && call.at("params") == args.at("expected"),
          "The command changed. Reopen the inspector.");
    const auto& catalog = narrative::source(host).commands();
    catalog.at(call.at("type")).parameters.validate(args.at("params"));
    call["params"] = args.at("params");
    doc["revision"] = doc.at("revision").get<unsigned>() + 1;
}

void route(EditorSession& host, Json& doc, const Json& args) {
    const auto& catalog = narrative::source(host).commands();
    auto& node = nodeById(doc,args.at("node"));
    auto& edge = outlet(node,args,catalog);
    check(!edge.value("ending",false),"An ending cannot have an outgoing connection");
    if (args.contains("expected")) {
        const auto& expected = args.at("expected");
        check(edge.value("next","") == expected.at("next") && edge.value("input","") == expected.at("input"),
              "This edge has changed");
    }
    setTarget(edge,args.at("next"),args.at("input"));
    // Plain dialogue edges retain the legacy format.
    if (!node.contains("command") && args.at("input")=="in" &&
        !nodeById(doc,args.at("next")).contains("command")) edge.erase("input");
    doc["revision"] = doc.at("revision").get<unsigned>() + 1;
}
} // namespace

void bypassNode(Json& doc, const Json& node, const Registry& catalog) {
    const auto id=node.at("id").get<std::string>();
    const auto edges=incoming(doc,id,true);
    if (edges.empty()) return;

    const Json* continuation=nullptr;
    if (node.contains("command")) {
        for (const auto& route : node.at("command").at("routes")) {
            if (route.at("next")==id) continue;
            check(!continuation || *continuation==route,"Reconnect the branches to one input before deleting this command.");
            continuation=&route;
        }
    } else if (node.contains("next") && node.at("next")!=id &&
               (!node.contains("choices") || node.at("choices").empty())) {
        continuation=&node;
    }
    check(continuation,"Reconnect incoming edges before deleting a node without a single continuation.");
    const auto next=continuation->at("next").get<std::string>();
    const auto& target=nodeById(doc,next);
    const auto first=narrative::defaultInput(target,catalog);
    const auto input=continuation->value("input",first);
    check(edges.entries.empty() || input==first,"A story entry cannot target a secondary input.");
    edges.connect(next,input,target.contains("command"));
}

void registerCommandEdits(EditRegistry& registry, EditorSession& session) {
    const Json name{{"type","string"},{"maxLength",96}};
    const Json node{{"type","string"},{"maxLength",256}};
    const Json choice{{"type","integer"},{"minimum",0},{"maximum",511}};
    const Json params{{"type","object"},{"additionalProperties",true}};
    const Json endpoint{{"type","object"},{"properties",{{"next",node},{"input",name}}},{"required",{"next","input"}}};
    const auto add = [&](const std::string& id, Mutation function, Json properties, Json required, bool merge=false) {
        const Json schema{{"type","object"},{"properties",std::move(properties)},{"required",std::move(required)}};
        registry.addSession({id,1,schema,false,false,true},authoredEdit(session,id,std::move(function)),
            [&session]{ return narrative::source(session).checkpoint(); },
            {false,merge,"node",false,historyScope});
    };
    registry.add({"story.command.list",1,{{"type","object"}},false,false,false},
        [&session](EditorContext&,const Json&) {
            return Json{{"version",1},{"commands",narrative::source(session).commands().descriptors()}};
        });
    add("story.command.insert",insert,
        {{"id",name},{"node",node},{"type",name},{"params",params},{"output",name},{"choice",choice}},
        {"node","type","id"});
    add("story.command.params",parameters,
        {{"node",node},{"type",name},{"params",params},{"expected",params}},
        {"node","type","params","expected"},true);
    add("story.graph.route",route,
        {{"node",node},{"output",name},{"choice",choice},{"next",node},{"input",name},{"expected",endpoint}},
        {"node","next","input"});
}
} // namespace azurerender::story
