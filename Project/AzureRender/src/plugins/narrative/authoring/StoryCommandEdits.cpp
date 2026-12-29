#include "StoryCommandEdits.hpp"
#include "StoryAuthoring.hpp"
#include "StorySourceSession.hpp"
#include "plugins/narrative/NarrativeDocument.hpp"
#include "narrative/CommandValidation.hpp"
#include "narrative/NarrativeCommandRegistry.hpp"

#include <stdexcept>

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

// Splice a node into a named branch. A terminal or a multi-choice line has
// no implicit outgoing edge: insert immediately before that line instead.
void redirectIncoming(Json& doc, const std::string& oldId, const std::string& id,
                      const std::string& input) {
    const auto redirect = [&](Json& edge) {
        if (edge.value("next","") == oldId) setTarget(edge,id,input);
    };
    for (auto& row : doc.at("nodes")) {
        redirect(row);
        if (row.contains("choices")) for (auto& edge : row.at("choices")) redirect(edge);
        if (row.contains("command")) for (auto& edge : row.at("command").at("routes")) redirect(edge);
    }
    if (doc.at("start") == oldId) doc["start"] = id;
    if (doc.contains("links")) for (auto& link : doc.at("links"))
        if (link.at("resume") == oldId) link["resume"] = id;
    if (doc.contains("hotspots")) for (auto& area : doc.at("hotspots"))
        if (area.at("node") == oldId) area["node"] = id;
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
        redirectIncoming(doc,anchor,id,input);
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

void bypassCommand(Json& doc, const Json& node) {
    const auto id=node.at("id").get<std::string>();
    const auto& routes=node.at("command").at("routes");
    Json continuation;
    for (const auto& route : routes) {
        if (route.at("next")==id) continue;
        check(continuation.is_null() || continuation==route,
              "Route the outgoing branches to one destination before deleting this command.");
        continuation=route;
    }
    check(!continuation.is_null(),"A self loop needs an exit before deletion.");
    redirectIncoming(doc,id,continuation.at("next"),continuation.at("input"));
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
