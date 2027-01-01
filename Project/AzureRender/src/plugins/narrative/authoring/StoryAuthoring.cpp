#include "plugins/narrative/NarrativeDocument.hpp"
#include "plugins/narrative/authoring/StoryAuthoring.hpp"
#include "StoryCommandEdits.hpp"

#include "editor/EditorSession.hpp"
#include "plugins/narrative/authoring/StorySourceSession.hpp"
#include "plugins/narrative/document/StoryTimeline.hpp"
#include "plugins/narrative/stages/StoryLayout.hpp"
#include "plugins/narrative/authoring/StoryChoices.hpp"
#include "plugins/narrative/authoring/StoryCast.hpp"
#include "plugins/narrative/authoring/StoryDiagnostics.hpp"
#include "editor/workbench/WorkbenchPresetService.hpp"
#include <algorithm>
#include <map>
#include <stdexcept>
#include <utility>

namespace azurerender::story {
namespace {
using Json = nlohmann::json;
} // namespace

Json& nodeById(Json& document, const std::string& id) {
    auto& nodes = document.at("nodes");
    const auto found = std::find_if(nodes.begin(), nodes.end(),
        [&](const auto& node) { return node.value("id", std::string{}) == id; });
    if (found == nodes.end()) throw std::invalid_argument("Unknown story node: " + id);
    return *found;
}

namespace {
std::size_t nodeIndex(const Json& document, const std::string& id) {
    const auto& nodes = document.at("nodes");
    const auto found = std::find_if(nodes.begin(), nodes.end(),
        [&](const auto& node) { return node.value("id", std::string{}) == id; });
    if (found == nodes.end()) throw std::invalid_argument("Unknown story node: " + id);
    return static_cast<std::size_t>(std::distance(nodes.begin(), found));
}

void bumpRevision(Json& document) {
    document["revision"] = document.value("revision", 0u) + 1u;
}

void editHotspot(Json& document, const Json& parameters) {
    const auto id = parameters.at("id").get<std::string>();
    const auto action = parameters.at("action").get<std::string>();
    if (!document.contains("hotspots")) document["hotspots"] = Json::array();
    auto& rows = document.at("hotspots");
    const auto it = std::find_if(rows.begin(), rows.end(), [&](const auto& row) { return row.at("id") == id; });
    if (parameters.contains("value") && parameters.at("value").contains("source") &&
        parameters.at("value").contains("node")) {
        const auto& value=parameters.at("value");
        if (it==rows.end() || it->value("source","")!=value.at("source") || it->value("node","")!=value.at("node"))
            checkNewRoute(document,value.at("source"),{{"next",value.at("node")}});
    }
    if (action == "add") {
        if (it != rows.end() || parameters.contains("expected") || parameters.at("value").at("id") != id)
            throw std::invalid_argument("Expected a new hotspot with a unique identifier");
        rows.push_back(parameters.at("value"));
    } else {
        if (it == rows.end() || !parameters.contains("expected") || *it != parameters.at("expected"))
            throw std::invalid_argument("Hotspot changed while editing. Reload the selected region.");
        if (action == "remove") rows.erase(it);
        else if (action == "set" && parameters.at("value").at("id") == id) *it = parameters.at("value");
        else throw std::invalid_argument("Expected a hotspot update or deletion");
    }
    bumpRevision(document);
}

void insertNode(Json& document, const Json& parameters) {
    const auto id = parameters.at("id").get<std::string>();
    const auto& source = document.at("nodes").front();
    Json node = { {"id", id}, {"text", parameters.value("text", std::string{})},
                  {"duration", parameters.value("duration", 0.0)} };
    if (document.contains("presets") || parameters.contains("preset"))
        node["preset"] = parameters.value("preset",source.value("preset",std::string{}));
    if (parameters.contains("speakerActor")) node["speakerActor"] = parameters.at("speakerActor");
    else node["speaker"] = parameters.value("speaker", source.value("speaker", std::string("Narrator")));
    if (parameters.contains("theme")) node["theme"] = parameters.at("theme");
    if (parameters.contains("next")) node["next"] = parameters.at("next");
    if (parameters.contains("actors")) node["actors"] = parameters.at("actors");
    insertRow(document,parameters,std::move(node));
}
} // namespace

void insertRow(Json& document, const Json& parameters, Json node) {
    const auto id = node.at("id").get<std::string>();
    if (std::find_if(document.at("nodes").begin(), document.at("nodes").end(),
            [&](const auto& node) { return node.value("id", std::string{}) == id; }) != document.at("nodes").end())
        throw std::invalid_argument("Story node already exists: " + id);
    const auto after = parameters.value("after", std::string{});
    const std::size_t offset = parameters.value("beforeAnchor",false) ? 0 : 1;
    auto& nodes = document.at("nodes");
    if (after.empty()) nodes.push_back(std::move(node));
    else nodes.insert(nodes.begin() + static_cast<std::ptrdiff_t>(nodeIndex(document, after) + offset), std::move(node));

    auto& chapters = document.at("chapters");
    Json* scene = nullptr;
    const auto chapterId = parameters.value("chapter", std::string{});
    const auto fragmentId = parameters.value("fragment", std::string{});
    if (!chapterId.empty() || !fragmentId.empty()) {
        for (auto& chapter : chapters) {
            if (!chapterId.empty() && chapter.at("id") != chapterId) continue;
            for (auto& candidate : chapter.at("scenes"))
                if (fragmentId.empty() || candidate.at("id") == fragmentId) { scene = &candidate; break; }
            if (scene) break;
        }
    }
    if (!scene && (!chapterId.empty() || !fragmentId.empty()))
        throw std::invalid_argument("Unknown chapter or scene for story insertion");
    if (!scene && !after.empty()) {
        for (auto& chapter : chapters) for (auto& candidate : chapter.at("scenes")) {
            const auto& members=candidate.at("nodes");
            if (std::find(members.begin(),members.end(),after)!=members.end()) scene=&candidate;
        }
    }
    if (!scene) scene = &chapters.front().at("scenes").front();
    auto& refs = (*scene)["nodes"];
    if (after.empty()) refs.push_back(id);
    else {
        const auto found = std::find(refs.begin(), refs.end(), after);
        if (found == refs.end()) refs.push_back(id);
        else refs.insert(found + static_cast<std::ptrdiff_t>(offset), id);
    }
    bumpRevision(document);
}

namespace {
void deleteNode(EditorSession& host, Json& document, const Json& parameters) {
    const auto id = parameters.at("node").get<std::string>();
    const auto index = nodeIndex(document, id);
    if (document.at("nodes").size() <= 1) throw std::invalid_argument("A story requires one node");
    bypassNode(document,document.at("nodes").at(index),narrative::source(host).commands());
    if (document.contains("preview") && document.at("preview").at("node")==id) document.erase("preview");
    document["nodes"].erase(document["nodes"].begin() + static_cast<std::ptrdiff_t>(index));
    for (auto& chapter : document.at("chapters")) for (auto& scene : chapter.at("scenes")) {
        auto& refs = scene["nodes"];
        refs.erase(std::remove(refs.begin(), refs.end(), id), refs.end());
    }
    bumpRevision(document);
}

void reorderNode(Json& document, const Json& parameters) {
    const auto id = parameters.at("node").get<std::string>();
    const auto before = parameters.value("before", std::string{});
    if (!before.empty() && id == before) return;
    auto& nodes = document["nodes"];
    const auto from = nodeIndex(document, id);
    Json moved = nodes.at(from);
    nodes.erase(nodes.begin() + static_cast<std::ptrdiff_t>(from));
    std::size_t destination = nodes.size();
    if (!before.empty()) {
        const auto found = std::find_if(nodes.begin(), nodes.end(), [&](const auto& node) { return node.at("id") == before; });
        if (found == nodes.end()) throw std::invalid_argument("Unknown reorder target: " + before);
        destination = static_cast<std::size_t>(std::distance(nodes.begin(), found));
    }
    nodes.insert(nodes.begin() + static_cast<std::ptrdiff_t>(destination), std::move(moved));
    for (auto& chapter : document.at("chapters")) for (auto& scene : chapter.at("scenes")) {
        auto& refs = scene["nodes"];
        const auto found = std::find(refs.begin(), refs.end(), id);
        if (found == refs.end()) continue;
        refs.erase(found);
        if (before.empty()) refs.push_back(id);
        else {
            const auto target = std::find(refs.begin(), refs.end(), before);
            if (target == refs.end()) refs.push_back(id); else refs.insert(target, id);
        }
        break;
    }
    bumpRevision(document);
}

void bindDraft(Json& document, WorkbenchPresetService& workbench, EditorContext& context,
               const Json& parameters) {
    const auto name = parameters.at("draft").get<std::string>();
    const auto values = workbench.draftValues(context, name);
    Json rows = Json::array();
    const auto scalar = [&](const char* command, const char* key) {
        if (values.contains(key) && values.at(key).is_number()) rows.push_back({command, values.at(key)});
    };
    scalar("layeredLight", "layeredLight"); scalar("layeredWeather", "layeredWeather");
    scalar("layeredBlur", "layeredBlur"); scalar("exposure", "exposure");
    scalar("lutContribution", "lutContribution"); scalar("bloomStrength", "bloomStrength");
    scalar("bloomThreshold", "bloomThreshold"); scalar("bloomSoftKnee", "bloomSoftKnee");
    scalar("bloomScatter", "bloomScatter"); scalar("lensRain", "lensRain");
    scalar("lensRipple", "lensRipple"); scalar("lensRadius", "lensRadius");
    if (values.contains("lensWeatherFirst") && values.at("lensWeatherFirst").is_boolean())
        rows.push_back({"lensWeatherFirst", values.at("lensWeatherFirst")});
    if (rows.empty()) throw std::invalid_argument("Workbench draft has no Story-compatible controls");
    const auto presetName = parameters.value("preset", name);
    document["presets"][presetName] = std::move(rows);
    nodeById(document, parameters.at("node").get<std::string>())["preset"] = presetName;
    bumpRevision(document);
}

void castAdd(Json& document, const Json& parameters) {
    const auto id = parameters.at("id").get<std::string>();
    if (document.at("cast").contains(id)) throw std::invalid_argument("Cast actor already exists: " + id);
    document["cast"][id] = parameters.at("actor");
    bumpRevision(document);
}

void castPatch(Json& document, const Json& parameters) {
    auto& cast = document.at("cast");
    const auto id = parameters.at("id").get<std::string>();
    if (!cast.contains(id)) throw std::invalid_argument("Unknown cast actor: " + id);
    const auto field = parameters.at("field").get<std::string>();
    if (field != "name" && field != "color" && field != "expressions" && field != "blink" && field != "mouth" && field != "layers")
        throw std::invalid_argument("Unknown cast field: " + field);
    cast[id][field] = parameters.at("value");
    bumpRevision(document);
}

void castDelete(Json& document, const Json& parameters) {
    const auto id = parameters.at("id").get<std::string>();
    if (!document.at("cast").contains(id)) throw std::invalid_argument("Unknown cast actor: " + id);
    for (const auto& node : document.at("nodes")) {
        if (node.value("speakerActor", std::string{}) == id) throw std::invalid_argument("Cast actor is still used as a speaker");
        for (const auto& actor : node.value("actors", Json::array()))
            if (actor.value("actor", std::string{}) == id) throw std::invalid_argument("Cast actor is still placed in a node");
    }
    document["cast"].erase(id);
    bumpRevision(document);
}

void editVariable(EditorSession& host, Json& document, const Json& parameters, bool remove) {
    const auto id=parameters.at("id").get<std::string>();
    const bool exists=document.contains("variables") && document.at("variables").contains(id);
    const bool guarded=parameters.contains("expected");
    if (parameters.value("create",false) && (guarded || exists))
        throw std::invalid_argument("Choose an unused variable name: "+id);
    if (guarded && (!exists || document.at("variables").at(id)!=parameters.at("expected")))
        throw std::invalid_argument("The variable has changed. Refresh its initial value.");
    if (remove) {
        const auto result=variableReferences(host.context(),document,id,0,narrative::source(host).asset());
        const auto& sites=result.at("variables").at(id).at("sites");
        if (!sites.empty()) {
            const auto& first=sites.front();
            throw std::invalid_argument("Variable still in use: "+first.at("file").get<std::string>()+
                " / "+first.at("node").get<std::string>()+" / "+first.at("field").get<std::string>());
        }
        if (!result.at("complete").get<bool>())
            throw std::invalid_argument("Incomplete reference scan: "+result.at("error").at("message").get<std::string>());
        document.at("variables").erase(id);
    } else {
        const auto& value=parameters.at("value");
        if (!value.is_boolean() && !value.is_number() && !value.is_string())
            throw std::invalid_argument("Story variable initial value must be scalar");
        if (guarded) {
            const auto& before=parameters.at("expected");
            if (value.is_number()!=before.is_number() || value.is_string()!=before.is_string())
                throw std::invalid_argument("An initial value must retain the declared variable type.");
        }
        document["variables"][id]=value;
    }
    bumpRevision(document);
}

void assignOnEntry(Json& document,const Json& parameters) {
    auto& node=nodeById(document,parameters.at("node").get<std::string>());
    if (node.value("set",Json::object())!=parameters.at("expected"))
        throw std::invalid_argument("Entry assignments changed. Reopen this line before editing.");
    const auto& value=parameters.at("value");
    if (value.empty()) node.erase("set");
    else node["set"]=value;
}

void skinPatch(Json& document, const Json& parameters) {
    static const std::map<std::string,Json::value_t> types{
        {"theme",Json::value_t::string},{"layout",Json::value_t::object},{"colors",Json::value_t::object}
    };
    const auto& field=parameters.at("field").get_ref<const std::string&>();
    const auto& value=parameters.at("value");
    const auto it=types.find(field);
    if (it==types.end() || it->second!=value.type()) throw std::invalid_argument("Invalid skin field: "+field);
    document["skin"][field]=value;
    if (field!="layout") bumpRevision(document);
}

} // namespace

EditRegistry::Handler authoredEdit(EditorSession& session, std::string operation, Mutation mutate) {
    return [&session, operation=std::move(operation), mutate=std::move(mutate)](EditorContext&, const Json& args) {
        auto& source = narrative::source(session);
        if (args.contains("generation") && args.at("generation")!=source.generation())
            throw std::invalid_argument("Story Graph changed. Try again.");
        const bool graph=operation.rfind("story.graph.",0)==0 || operation=="hotspot" ||
                         (source.pendingRoutes() && (operation=="choice" || operation=="patch" ||
                                                    operation=="story.command.params" || operation=="assign"));
        if (!graph && source.pendingRoutes()) throw std::invalid_argument("Connect the remaining outputs or discard the draft first.");
        auto candidate = source.editing();
        mutate(session,candidate,args);
        const auto revision = candidate.value("revision",0);
        if (graph) source.writeGraph(std::move(candidate));
        else source.write(std::move(candidate));
        return Json{{"node",args.value("id",args.value("node",""))},
                    {"operation",operation},{"field",args.value("field","")},{"revision",revision}};
    };
}

EditRegistry::Handler authoringHandler(EditorSession& session, const std::string& operation) {
    // Resolve the operation once during installation. Project command types
    // never enter this table of host editing primitives.
    const auto simple = [](void(*edit)(Json&,const Json&)) -> Mutation {
        return [edit](EditorSession&,Json& doc,const Json& args){ edit(doc,args); };
    };
    static const std::map<std::string,Mutation> edits{
        {"patch",simple(patchLine)}, {"insert",simple(insertNode)}, {"delete",deleteNode},
        {"reorder",simple(reorderNode)}, {"style",simple(StoryLayout::style)}, {"layout",simple(StoryLayout::edit)},
        {"hotspot",simple(editHotspot)}, {"cast-add",simple(castAdd)}, {"cast-patch",simple(castPatch)},
        {"cast-delete",simple(castDelete)}, {"assign",simple(assignOnEntry)}, {"skin-patch",simple(skinPatch)},
        {"timeline",[](EditorSession& host,Json& doc,const Json& args) {
            const auto& view = narrative::sequence(host);
            const auto* tracks=view.graph()->projection().tracks();
            auto request=args;
            // Normalize the original public operation at its boundary.
            if (args.contains("actor")) {
                const auto actor=args.at("actor").get<std::string>();
                const auto lane=args.at("lane").get<std::string>();
                if (args.contains("scope") || (!actor.empty() && (cueLane(lane) || !tracks ||
                        tracks->scopeField(lane)!="actor")))
                    throw std::invalid_argument("Invalid legacy timeline scope");
                request["scope"]=actor;
                request.erase("actor");
            }
            editTimeline(nodeById(doc,args.at("node")),request,tracks);
        }},
        {"choice",[](EditorSession&,Json& doc,const Json& args) {
            editChoice(doc,nodeById(doc,args.at("node")),args);
        }},
        {"bind-draft",[](EditorSession& host,Json& doc,const Json& args) {
            bindDraft(doc,host.workbenchPresets(),host.context(),args);
        }},
        {"story.cast.copy",[](EditorSession& host,Json& doc,const Json& args) {
            const auto& scene = narrative::sequence(host).scene();
            if (!scene) throw std::invalid_argument("Open a layered scene before copying a cast actor.");
            auto actor = copyCast(doc,*scene,args);
            castAdd(doc,{{"actor",std::move(actor)},{"id",args.at("id")}});
        }},
        {"story.cast.stage",[](EditorSession&,Json& doc,const Json& args) {
            editCastPlacement(doc,nodeById(doc,args.at("node")),args);
            bumpRevision(doc);
        }},
        {"variable-set",[](EditorSession& host,Json& doc,const Json& args) {
            editVariable(host,doc,args,false);
        }},
        {"variable-remove",[](EditorSession& host,Json& doc,const Json& args) {
            editVariable(host,doc,args,true);
        }},
        {"pose",[](EditorSession&,Json& doc,const Json& args) {
            auto request=args;
            request["field"]="pose";
            patchLine(doc,request);
        }}
    };
    return authoredEdit(session,operation,edits.at(operation));
}
} // namespace azurerender::story
