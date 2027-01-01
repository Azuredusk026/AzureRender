#include "StoryCommandEdits.hpp"
#include "StoryAuthoring.hpp"
#include "StoryChoices.hpp"
#include "StorySourceSession.hpp"
#include "plugins/narrative/NarrativeDocument.hpp"
#include "narrative/NarrativeCommandRegistry.hpp"
#include <algorithm>
#include <set>

namespace azurerender::story {
namespace {
using Json = nlohmann::json;

std::string availableId(const Json& document, const std::string& stem) {
    std::set<std::string> used;
    for (const auto& row : document.at("nodes")) used.insert(row.at("id"));
    for (std::size_t index = 1;; ++index) {
        auto name = stem + std::to_string(index);
        if (!used.count(name)) return name;
    }
}

Json newNode(const Json& graph, const Json& anchor, const Json& args,
             const narrative::NarrativeCommandRegistry& commands) {
    const auto kind = args.at("kind").get<std::string>();
    if (kind == "command") {
        const auto& schema = commands.at(args.at("type"));
        Json routes = Json::object();
        for (const auto& output : schema.outputs) routes[output.id] = Json::object();
        return {{"id",availableId(graph,"action")},
                {"command",{{"type",schema.id},{"params",schema.parameters.defaults()},{"routes",std::move(routes)}}}};
    }
    if (kind != "dialogue" && kind != "choice") throw std::invalid_argument("Unknown Story Graph node type.");
    const bool choice = kind == "choice";
    Json row = {{"id",availableId(graph,choice ? "branch" : "line")},{"duration",1.},
                {"text",choice ? "What happens next?" : "New line"}};
    if (anchor.contains("speakerActor")) row["speakerActor"] = anchor.at("speakerActor");
    else row["speaker"] = anchor.value("speaker","Narrator");
    if (graph.contains("presets") && !graph.at("presets").empty())
        row["preset"] = anchor.value("preset",graph.at("presets").begin().key());
    if (choice) {
        const auto count = std::min(2u, graph.value("choiceSlots",512u));
        if (!count) throw std::invalid_argument("This story has no choice slots.");
        for (unsigned i=0; i<count; ++i)
            editChoice(graph,row,{{"action","add"},{"index",i},{"value",{{"text",i ? "Option B" : "Option A"}}}});
    }
    return row;
}

template<class Test> void removeRows(Json& rows, Test test) {
    rows.erase(std::remove_if(rows.begin(), rows.end(), test),rows.end());
}

// Delete a selection in one edit. Keep the labels, tests and effects of
// surviving outgoing ports. Required targets become ordinary routing drafts.
void removeSelection(Json& graph, const Json& selection) {
    std::set<std::string> removed;
    for (const auto& id : selection) removed.insert(id.get<std::string>());
    auto& nodes = graph.at("nodes");
    const auto before = nodes.size();
    const auto gone = [&](const Json& row,const char* key){ return removed.count(row.value(key,""))!=0; };
    removeRows(nodes,[&](const Json& row){ return gone(row,"id"); });
    if (nodes.empty()) throw std::invalid_argument("A story needs at least one node.");
    if (before - nodes.size() != selection.size()) throw std::invalid_argument("Select existing nodes only once.");
    if (gone(graph,"start")) graph["start"] = nodes.front().at("id");
    if (graph.contains("preview") && gone(graph.at("preview"),"node")) graph.erase("preview");
    auto& chapters = graph.at("chapters");
    for (auto& chapter : chapters) {
        auto& scenes = chapter.at("scenes");
        for (auto& scene : scenes)
            removeRows(scene.at("nodes"),[&](const Json& id){return removed.count(id.get<std::string>())!=0;});
        removeRows(scenes,[](const Json& scene){return scene.at("nodes").empty();});
    }
    removeRows(chapters,[](const Json& chapter){return chapter.at("scenes").empty();});
    if (graph.contains("links")) for (const auto& link : graph.at("links"))
        if (gone(link,"resume")) throw std::invalid_argument("Reassign the activity's return node before deleting it.");
    if (graph.contains("hotspots")) {
        auto& regions = graph.at("hotspots");
        removeRows(regions,[&](const Json& item){return gone(item,"source");});
        for (auto& region : regions) if (gone(region,"node")) region.erase("node");
    }
    const auto disconnect = [&](Json& edge) {
        if (gone(edge,"next")) {
            edge.erase("next");
            edge.erase("input");
        }
    };
    for (auto& row : nodes) {
        disconnect(row);
        if (row.contains("choices")) for (auto& edge : row.at("choices")) disconnect(edge);
        if (row.contains("command")) for (auto& edge : row.at("command").at("routes")) disconnect(edge);
    }
}

Json editGraph(EditorSession& session, const std::string& action, const Json& args) {
    auto& source = narrative::source(session);
    auto graph = source.editing();
    if (args.at("generation")!=source.generation()) throw std::invalid_argument("Story Graph changed. Try again.");
    if (graph.value("storyVersion",1)!=2) throw std::invalid_argument("Open a Story v2 asset.");
    std::string id;
    const bool adding = action=="create" || action=="duplicate";
    if (adding) {
        const auto after = args.value("node",graph.at("start").get<std::string>());
        const auto& anchor = nodeById(graph,after);
        auto row = action=="duplicate" ? anchor : newNode(graph,anchor,args,source.commands());
        if (action=="duplicate") row["id"] = availableId(graph,"copy");
        id = row.at("id");
        insertRow(graph,{{"after",after}},std::move(row));
    } else {
        if (action=="entry") {
            id = args.at("node");
            nodeById(graph,id);
            if (graph.at("start")==id) throw std::invalid_argument("This node is already the entry.");
            graph["start"] = id;
        } else removeSelection(graph,args.at("nodes"));
        graph["revision"] = graph.at("revision").get<unsigned>()+1;
    }
    source.writeGraph(std::move(graph));
    if (adding) {
        source.arrange(Json::array({{{"node",id},{"x",args.at("x")},{"y",args.at("y")}}}));
        if (!source.pendingRoutes()) narrative::sequence(session).seek({id,0.});
    }
    return {{"node",id},{"generation",source.generation()},{"pendingRoutes",source.pendingRoutes()}};
}
} // namespace

void registerGraphEdits(EditRegistry& registry, EditorSession& session) {
    const Json node{{"type","string"},{"maxLength",256}};
    const Json axis{{"type","number"},{"minimum",-1.e7},{"maximum",1.e7}};
    const auto add = [&](const std::string& action, Json fields, Json required) {
        fields["generation"] = {{"type","integer"},{"minimum",0}};
        required.push_back("generation");
        const Json schema{{"type","object"},{"properties",std::move(fields)},{"required",std::move(required)}};
        registry.addSession({"story.graph."+action,1,schema,false,false,true},
            [&session,action](EditorContext&,const Json& args){return editGraph(session,action,args);},
            [&session]{return narrative::source(session).checkpoint();},{false,false,"",false,historyScope});
    };
    add("create",{{"node",node},{"kind",node},{"type",node},{"x",axis},{"y",axis}},{"kind","x","y"});
    add("duplicate",{{"node",node},{"x",axis},{"y",axis}},{"node","x","y"});
    add("entry",{{"node",node}},{"node"});
    add("remove",{{"nodes",{{"type","array"},{"minItems",1},{"maxItems",4096},{"items",node}}}},{"nodes"});
}
} // namespace azurerender::story
