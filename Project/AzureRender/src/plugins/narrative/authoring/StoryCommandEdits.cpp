#include "StoryCommandEdits.hpp"
#include "StoryAuthoring.hpp"
#include "StoryChoices.hpp"
#include "StorySourceSession.hpp"
#include "plugins/narrative/NarrativeDocument.hpp"
#include "narrative/CommandValidation.hpp"
#include "narrative/NarrativeCommandRegistry.hpp"

#include <map>
#include <set>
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
            if (edge.value("next","")==id) edges.commands.push_back(&edge);
    }
    entry(doc,"start");
    if (doc.contains("links")) for (auto& link : doc.at("links")) entry(link,"resume");
    if (doc.contains("hotspots")) for (auto& area : doc.at("hotspots")) entry(area,"node");
    return edges;
}

template<class Row>
auto& outlet(Row& node, const Json& args, const Registry& catalog) {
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

template<class Document>
auto& hotspot(Document& doc, const Json& args) {
    check(!args.contains("output") && !args.contains("choice"),"A hotspot has only one output.");
    for (auto& area : doc.at("hotspots"))
        if (area.at("id")==args.at("hotspot") && (!area.contains("source") || area.at("source")==args.at("node")))
            return area;
    throw std::invalid_argument("The hotspot has changed.");
}

void route(EditorSession& host, Json& doc, const Json& args) {
    const auto& catalog = narrative::source(host).commands();
    const auto problem=routeProblem(doc,args,catalog,!narrative::source(host).asset().empty());
    if (!problem.empty()) throw std::invalid_argument(problem);
    if (args.contains("hotspot")) {
        auto& area=hotspot(doc,args);
        area["node"]=args.at("next");
        doc["revision"]=doc.value("revision",0u)+1;
        return;
    }
    auto& node = nodeById(doc,args.at("node"));
    auto& edge = outlet(node,args,catalog);
    if (args.contains("expected")) {
        const auto& expected = args.at("expected");
        check(edge.value("next","") == expected.at("next") && edge.value("input","") == expected.at("input"),
              "This edge has changed");
    }
    if (args.contains("link")) {
        edge.erase("next");
        edge.erase("input");
        edge["link"]=args.at("link");
    } else {
        setTarget(edge,args.at("next"),args.at("input"));
        // Plain dialogue edges retain the legacy format.
        if (!node.contains("command") && args.at("input")=="in" &&
            !nodeById(doc,args.at("next")).contains("command")) edge.erase("input");
    }
    // Choice edits are local to their chapter. The source generation guards
    // the gesture without rewriting the book's revision in another file.
    if (!args.contains("choice")) doc["revision"]=doc.value("revision",0u)+1;
}

void disconnect(EditorSession& host, Json& doc, const Json& args) {
    const auto& catalog=narrative::source(host).commands();
    bool onlyChoices=true;
    for (const auto& item : args.at("edges")) {
        auto& node=nodeById(doc,item.at("node"));
        onlyChoices=onlyChoices && item.contains("choice");
        if (item.contains("hotspot")) {
            check(hotspot(doc,item).erase("node")!=0,"The hotspot is already disconnected.");
        } else {
            check(!node.contains("command") || item.contains("output"),"Select a command output.");
            auto& edge=outlet(node,item,catalog);
            check(edge.contains("next") || edge.contains("link"),"This output is already disconnected.");
            edge.erase("next");
            edge.erase("input");
            edge.erase("link");
        }
    }
    if (!onlyChoices) doc["revision"]=doc.value("revision",0u)+1;
}

void addChoice(EditorSession& host, Json& doc, const Json& args) {
    auto& node=nodeById(doc,args.at("node"));
    check(!node.contains("command") && (!node.value("ending",false) || !narrative::source(host).asset().empty()),
          "This node cannot have choices.");
    editChoice(doc,node,{{"action","add"},{"index",args.at("index")},{"value",args.at("value")}});
}
bool closesCycle(const Json& doc, const std::string& from, const std::string& to) {
    if (from==to) return true;
    // Include off-page routes and activity resumes. A global hotspot is
    // an external trigger and has no single graph predecessor.
    std::map<std::string,std::vector<std::string>> outgoing;
    for (const auto& node : doc.at("nodes")) {
        const auto& id=node.at("id").get_ref<const std::string&>();
        auto& edges=outgoing[id];
        const auto add=[&](const Json& edge) {
            if (edge.contains("next")) edges.push_back(edge.at("next"));
            else if (edge.contains("link")) edges.push_back(doc.at("links").at(edge.at("link")).at("resume"));
        };
        add(node);
        if (node.contains("choices")) for (const auto& edge : node.at("choices")) add(edge);
        if (node.contains("command")) for (const auto& edge : node.at("command").at("routes")) add(edge);
    }
    if (doc.contains("hotspots")) for (const auto& area : doc.at("hotspots"))
        if (area.contains("source") && area.contains("node")) outgoing[area.at("source")].push_back(area.at("node"));
    std::vector<std::string> todo{to};
    std::set<std::string> seen;
    while (!todo.empty()) {
        auto id=std::move(todo.back());
        todo.pop_back();
        if (id==from) return true;
        if (!seen.insert(id).second) continue;
        const auto& edges=outgoing.at(id);
        todo.insert(todo.end(),edges.begin(),edges.end());
    }
    return false;
}
} // namespace

void checkNewRoute(const Json& doc, const std::string& from, const Json& edge) {
    if (!edge.contains("next") && !edge.contains("link")) return;
    const auto& to=edge.contains("next") ? edge.at("next") : doc.at("links").at(edge.at("link")).at("resume");
    check(!closesCycle(doc,from,to),"This connection would create a cycle.");
}

std::string routeProblem(const Json& doc, const Json& args, const Registry& catalog, bool extendEnding) {
    const std::string from=args.at("node"), to=args.at("next");
    if (from==to) return "A node cannot connect to itself.";
    const Json* target=nullptr;
    const Json* source=nullptr;
    for (const auto& node : doc.at("nodes")) {
        if (node.at("id")==to) target=&node;
        if (node.at("id")==from) source=&node;
    }
    if (!target || !source) return "The node no longer exists.";
    const auto first=narrative::defaultInput(*target,catalog);
    if (args.contains("link")) {
        if (source->contains("command") || args.contains("hotspot")) return "Only dialogue and choices can start an activity.";
        if (args.at("input")!=first || doc.at("links").at(args.at("link")).at("resume")!=to)
            return "The return port has changed.";
    }
    if (args.contains("hotspot")) {
        if (args.at("input")!=first) return "Connect a hotspot to the default input.";
        if (hotspot(doc,args).value("node","")==to) return "The hotspot is already connected to this node.";
    } else {
        if (!extendEnding && source->value("ending",false)) return "An ending cannot have an outgoing connection.";
        const auto& edge=outlet(*source,args,catalog);
        if (args.contains("link") ? edge.value("link","")==args.at("link") :
            edge.value("next","")==to && edge.value("input",first)==args.at("input"))
            return "This connection already exists.";
    }
    return closesCycle(doc,from,to) ? "This connection would create a cycle." : "";
}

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
    const Json generation{{"type","integer"},{"minimum",0}};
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
        {{"node",node},{"output",name},{"choice",choice},{"hotspot",name},{"next",node},{"input",name},
         {"expected",endpoint},{"generation",generation},{"link",name}},
        {"node","next","input"});
    const Json edge{{"type","object"},{"properties",{{"node",node},{"output",name},{"choice",choice},{"hotspot",name}}},
                    {"required",{"node"}}};
    add("story.graph.disconnect",disconnect,
        {{"generation",generation},{"edges",{{"type","array"},{"minItems",1},{"maxItems",65536},{"items",edge}}}},
        {"generation","edges"});
    const Json value{{"type","object"},{"properties",{{"text",{{"type","string"},{"maxLength",4096}}},
                      {"when",Json::object()},{"set",Json::object()}}},{"required",{"text"}}};
    add("story.graph.add-choice",addChoice,
        {{"generation",generation},{"node",node},{"index",choice},{"value",value}},{"generation","node","index","value"});
    const Json axis{{"type","number"},{"minimum",-1.e7},{"maximum",1.e7}};
    const Json point{{"type","object"},{"properties",{{"node",node},{"x",axis},{"y",axis}}},{"required",{"node","x","y"}}};
    for (const bool arrange : {true,false}) {
        Json schema{{"type","object"},{"properties",{{"generation",generation}}},{"required",{"generation"}}};
        if (arrange) {
            schema["properties"]["positions"]={{"type","array"},{"minItems",1},{"maxItems",4096},{"items",point}};
            schema["required"].push_back("positions");
        }
        registry.addSession({arrange ? "story.graph.arrange" : "story.graph.discard",1,schema,false,false,true},
            [&session,arrange](EditorContext&,const Json& args) {
                auto& source=narrative::source(session);
                check(args.at("generation")==source.generation(),"Story Graph changed. Try again.");
                if (arrange) source.arrange(args.at("positions"));
                else source.discardRoutes();
                return Json{{"generation",source.generation()}};
            },[&session]{return narrative::source(session).checkpoint();},{false,false,"",false,historyScope});
    }
}
} // namespace azurerender::story
