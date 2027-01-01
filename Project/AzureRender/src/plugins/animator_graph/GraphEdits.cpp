#include "GraphEdits.hpp"
#include "editor/commands/DocumentVersion.hpp"
#include <algorithm>
#include <map>
#include <set>

namespace azurerender::animator_graph {
namespace {
using Keys = std::initializer_list<const char*>;

void require(bool value, const char* message) {
    if (!value) throw std::invalid_argument(message);
}

void patch(Json& target, const Json& fields, Keys allowed) {
    require(fields.is_object() && !fields.empty(), "请填写属性");
    for (const auto& [key, value] : fields.items()) {
        require(std::find(allowed.begin(), allowed.end(), key) != allowed.end(), "属性不属于当前编辑项");
        if (value.is_null()) target.erase(key);
        else target[key] = value;
    }
}

void rename(Json& item, const char* field, const std::string& before, const std::string& after) {
    if (item.contains(field) && item.at(field) == before) item[field] = after;
}

void renameInput(Json& document, const std::string& before, const std::string& after) {
    for (std::size_t i = 0; i < layerCount(document); ++i) {
        auto& graph = graphAt(document, i);
        for (auto& edge : graph.at("transitions"))
            for (auto& condition : edge.at("conditions")) rename(condition, "parameter", before, after);
        for (auto& state : graph.at("states")) {
            rename(state, "timeParameter", before, after);
            if (!state.contains("blendSpace")) continue;
            for (const auto key : {"x", "y"}) rename(state.at("blendSpace"), key, before, after);
        }
        if (!i) continue;
        auto& layer = document.at("graphLayers").at(i-1);
        rename(layer, "weightParameter", before, after);
        if (layer.contains("visibilitySets"))
            for (auto& set : layer.at("visibilitySets")) rename(set, "parameter", before, after);
    }
}

void editParameter(Json& document, const std::string& action, std::size_t index, const Json& fields) {
    auto& rows = document.at("parameters");
    if (action == "parameter.remove") { rows.at(index); rows.erase(index); return; }
    const bool add = action == "parameter.add";
    Json row = add ? Json::object() : rows.at(index);
    patch(row, fields, {"name", "type", "default"});
    if (!fields.contains("default") && (add || row.at("type") != rows.at(index).at("type")))
        row["default"] = defaultValue(row.at("type"));
    if (add) rows.push_back(std::move(row));
    else {
        if (row.at("name") != rows[index].at("name"))
            renameInput(document, rows[index].at("name"), row.at("name"));
        rows[index] = std::move(row);
    }
}

void editLayer(Json& document, const std::string& action, std::size_t layer,
               std::size_t target, const Json& fields) {
    if (action == "layer.add") {
        require(!document.contains("clipLayers"), "固定片段层与状态机层由不同格式定义");
        Json row{{"blendMode","override"},{"weight",1.0},{"graph",simpleGraph("Idle",0)}};
        patch(row, fields, {"id","weight","mask","blendMode","weightParameter","referenceSeconds"});
        document["schemaVersion"] = 7;
        document["graphLayers"].push_back(std::move(row));
        return;
    }
    require(layer && layer < layerCount(document), "基础层固定在第一个位置");
    auto& rows = document.at("graphLayers");
    if (action == "layer.remove") {
        rows.erase(layer-1);
        if (rows.empty()) {
            document.erase("graphLayers");
            document["schemaVersion"] = 6;
        }
    } else if (action == "layer.move") {
        require(target && target <= rows.size(), "目标层超出范围");
        auto row = std::move(rows[layer-1]);
        rows.erase(layer-1);
        rows.insert(rows.begin()+static_cast<Json::difference_type>(target-1), std::move(row));
    } else {
        auto& row = rows.at(layer-1);
        patch(row, fields, {"id","weight","mask","blendMode","weightParameter","referenceSeconds"});
        if (row.value("blendMode","override") == "override") row.erase("referenceSeconds");
    }
}

void removeStates(Json& graph, const Json& indices) {
    auto& states = graph.at("states");
    std::set<std::string> names;
    for (const auto& index : indices)
        require(names.insert(states.at(index.get<std::size_t>()).at("name").get<std::string>()).second,
                "请勿重复删除同一状态");
    require(!names.empty() && names.size() < states.size(), "每层至少需要一个状态");
    const auto removed = [&](const Json& name) { return names.count(name.get_ref<const std::string&>()) != 0; };
    states.erase(std::remove_if(states.begin(),states.end(),[&](const Json& row) {
        return removed(row.at("name"));
    }),states.end());
    if (removed(graph.at("initial"))) graph["initial"] = states.front().at("name");
    for (const std::string key : {"transitions","timeline","branches"}) {
        if (!graph.contains(key)) continue;
        auto& rows = graph.at(key);
        rows.erase(std::remove_if(rows.begin(),rows.end(),[&](const Json& edge) {
            return removed(edge.at("from")) || removed(edge.at("to"));
        }),rows.end());
        if (key != "transitions" && rows.empty()) graph.erase(key);
    }
}

void editState(Json& graph, const std::string& action, std::size_t index, const Json& fields) {
    auto& states = graph.at("states");
    auto& edges = graph.at("transitions");
    if (action == "state.add") {
        Json row{{"clip",0},{"loop",true}};
        patch(row, fields, {"name","clip","loop","editorPlaybackRate"});
        // The player consumes native edges. Add one new source to each wildcard group.
        std::map<std::string,Json> copies;
        std::vector<std::string> order;
        for (const auto& edge : edges) {
            const auto group = anyGroup(edge);
            if (!group.empty() && copies.emplace(group, edge).second) order.push_back(group);
        }
        for (const auto& id : order) {
            copies[id]["from"] = row.at("name");
            edges.push_back(std::move(copies[id]));
        }
        states.push_back(std::move(row));
        return;
    }
    auto& row = states.at(index);
    const auto before = row.at("name").get<std::string>();
    if (action == "state.entry") { graph["initial"] = before; return; }
    patch(row, fields, {"name","clip","loop","editorPlaybackRate"});
    if (row.at("name") == before) return;
    rename(graph, "initial", before, row.at("name"));
    for (const auto key : {"transitions","timeline","branches"}) {
        if (!graph.contains(key)) continue;
        for (auto& edge : graph.at(key)) {
            rename(edge, "from", before, row.at("name"));
            rename(edge, "to", before, row.at("name"));
        }
    }
}

void editTransition(Json& graph, const std::string& action, std::size_t index, const Json& fields, bool any) {
    auto& edges = graph.at("transitions");
    const bool add = action == "transition.add";
    const std::string group = add ? (any ? newDocumentIdentity() : "") : anyGroup(edges.at(index));
    if (action == "transition.remove") {
        if (group.empty()) edges.erase(index);
        else edges.erase(std::remove_if(edges.begin(), edges.end(), [&](const Json& e) {
            return anyGroup(e) == group;
        }), edges.end());
        return;
    }
    Json edge = add ? Json::object() : edges.at(index);
    patch(edge, fields, {"from","to","match","conditions","blendSeconds","afterSeconds","repeatExit","startSeconds"});
    if (add || fields.contains("from") || fields.contains("to")) {
        const auto problem=transitionProblem(graph,edge.value("from",""),edge.at("to"),!group.empty(),
                                             add ? nullptr : &edges.at(index));
        if (!problem.empty()) throw std::invalid_argument(problem);
    }
    if (group.empty()) {
        if (add) edges.push_back(std::move(edge));
        else edges[index] = std::move(edge);
        return;
    }
    require(!fields.contains("from"), "Any State 过渡的来源由当前层决定");
    if (add) {
        require(graph.at("states").size() >= 2, "Any State 至少需要两个状态");
        edge["editorAnyState"] = group;
        for (const auto& source : graph.at("states")) {
            if (source.at("name") == edge.at("to")) continue;
            edge["from"] = source.at("name");
            edges.push_back(edge);
        }
    } else {
        for (auto& item : edges) if (anyGroup(item) == group) {
            if (item.at("from") == edge.at("to")) item["from"] = item.at("to");
            patch(item, fields, {"to","match","conditions","blendSeconds","afterSeconds","repeatExit","startSeconds"});
        }
    }
}

void disconnect(Json& graph,const Json& indices) {
    const auto visible=visibleEdges(graph);
    std::map<std::string,std::set<std::size_t>> remove;
    std::set<std::string> wildcards;
    for (const auto& id:indices) {
        const auto number=id.get<std::size_t>();
        require(number && number<=visible.size(),"入口必须指向一个状态。");
        const auto& ref=visible[number-1];
        require(remove[ref.table].insert(ref.index).second,"请勿重复断开同一条连线。");
        const auto group=anyGroup(graph.at(ref.table).at(ref.index));
        if (!group.empty()) wildcards.insert(group);
    }
    for (const auto& [table,items]:remove) {
        auto& rows=graph.at(table);
        for (std::size_t i=rows.size();i-- > 0;)
            if (items.count(i) || wildcards.count(anyGroup(rows.at(i)))) rows.erase(i);
        if (table!="transitions" && rows.empty()) graph.erase(table);
    }
}
} // namespace

std::string transitionProblem(const Json& graph,const std::string& from,const std::string& to,
                              bool any,const Json* replaced) {
    if (any && graph.at("states").size()<2) return "Any State 至少需要两个状态。";
    std::map<std::string,std::vector<std::string>> next;
    const auto skip=replaced ? anyGroup(*replaced) : std::string{};
    for (const auto* table:{"transitions","timeline","branches"}) {
        if (!graph.contains(table)) continue;
        for (const auto& edge:graph.at(table)) {
            if (&edge==replaced || (!skip.empty() && anyGroup(edge)==skip)) continue;
            next[edge.at("from").get<std::string>()].push_back(edge.at("to"));
        }
    }
    std::set<std::string> seen;
    std::vector<std::string> pending{to};
    while (!pending.empty()) {
        const auto name=pending.back();
        pending.pop_back();
        if (any ? name!=to : name==from) return "此过渡会形成环路。";
        if (!seen.insert(name).second) continue;
        if (const auto it=next.find(name);it!=next.end())
            pending.insert(pending.end(),it->second.begin(),it->second.end());
    }
    return {};
}

Json defaultValue(const std::string& type, bool condition) {
    if (type == "int") return 0;
    if (type == "float") return 0.;
    return condition;
}

Json firstCondition(const Json& parameter) {
    return {{"parameter",parameter.at("name")},{"op","=="},{"value",defaultValue(parameter.at("type"), true)}};
}

Json simpleGraph(const std::string& initial, unsigned clip) {
    return {{"schemaVersion",6},{"initial",initial},{"transitions",Json::array()},
            {"states",Json::array({Json{{"name",initial},{"clip",clip},{"loop",true}}})}};
}

void applyGraphEdit(Json& root, const std::string& action, const Json& args) {
    const auto layer = args.value("layer", std::size_t(0));
    const auto index = args.value("index", std::size_t(0));
    const auto fields = args.value("fields", Json::object());
    if (action.rfind("layer.",0) == 0) editLayer(root, action, layer, index, fields);
    else if (action.rfind("parameter.",0) == 0) editParameter(root, action, index, fields);
    else {
        auto& graph = graphAt(root, layer);
        if (action == "state.remove") removeStates(graph,Json::array({index}));
        else if (action == "state.remove-many") removeStates(graph,args.at("indices"));
        else if (action.rfind("state.",0) == 0) editState(graph, action, index, fields);
        else if (action.rfind("transition.",0) == 0)
            editTransition(graph, action, index, fields, args.value("any",false));
        else if (action=="disconnect") disconnect(graph,args.at("edges"));
        else if (action == "timing.patch") {
            auto& row=graph.at(args.value("branch",false) ? "branches" : "timeline").at(index);
            if (fields.contains("from") || fields.contains("to")) {
                const auto problem=transitionProblem(graph,fields.value("from",row.at("from").get<std::string>()),
                    fields.value("to",row.at("to").get<std::string>()),false,&row);
                if (!problem.empty()) throw std::invalid_argument(problem);
            }
            patch(row,fields,{"from","to","afterSeconds","blendSeconds","startSeconds"});
        }
        else throw std::invalid_argument("未知动画操作");
    }
}

std::vector<EdgeRef> visibleEdges(const Json& graph) {
    std::vector<EdgeRef> result;
    std::set<std::string> groups;
    for (const auto key : {"transitions","timeline","branches"}) {
        if (!graph.contains(key)) continue;
        const auto& edges = graph.at(key);
        for (std::size_t i=0; i<edges.size(); ++i) {
            const auto group = anyGroup(edges.at(i));
            if (group.empty() || groups.insert(group).second) result.push_back({key,i});
        }
    }
    return result;
}

void validateEditorFields(const Json& document) {
    require(document.at("schemaVersion") == 6 || document.at("schemaVersion") == 7,
            "图编辑器需要 v6 或 v7 动画控制器");
    for (std::size_t layer=0; layer<layerCount(document); ++layer) {
        const auto& graph = graphAt(document,layer);
        for (const auto& state : graph.at("states")) {
            const double rate = state.value("editorPlaybackRate",1.);
            require(rate >= .05 && rate <= 4, "状态播放速度须在 0.05 至 4 之间");
        }
        std::map<std::string,Json> prototype;
        std::map<std::string,std::set<std::string>> sources;
        for (const auto& edge : graph.at("transitions")) {
            const auto id = anyGroup(edge);
            if (id.empty()) continue;
            Json common = edge;
            common.erase("from");
            require(prototype.emplace(id, common).first->second == common &&
                    sources[id].insert(edge.at("from").get<std::string>()).second,
                    "Any State 组的条件不一致或来源重复");
        }
        for (const auto& group : sources)
            require(group.second.size()+1 == graph.at("states").size(), "Any State 组缺少来源");
    }
}
}
