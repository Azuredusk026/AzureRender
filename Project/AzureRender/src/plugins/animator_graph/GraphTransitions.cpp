#include "GraphPanel.hpp"
#include "ui/localization/Localization.hpp"
#include <algorithm>

namespace azurerender::animator_graph {
using Style = ui::ButtonVariant;
namespace {
using Id = ui::NodeGraphId;

bool choose(const char* label, const Json& choices, std::string& name, const std::string& exclude = {}) {
    bool changed = false;
    if (ImGui::BeginCombo(label,name.c_str())) {
        for (const auto& row : choices) {
            const auto& value = row.at("name").get_ref<const std::string&>();
            if (value == exclude) continue;
            if (ImGui::Selectable(value.c_str(),value == name)) { name = value; changed = true; }
        }
        ImGui::EndCombo();
    }
    return changed;
}

const Json& parameterNamed(const Json& parameters, const std::string& name) {
    const auto it = std::find_if(parameters.begin(),parameters.end(),[&](const Json& p) {
        return p.at("name") == name;
    });
    if (it == parameters.end()) throw std::logic_error("Missing typed animation input");
    return *it;
}
}

void GraphPanel::connect(Id from, Id to) {
    const auto& graph = graphAt(*root,w.layer);
    const auto& states = graph.at("states");
    if (to < GraphCanvas::firstState || from == to) { w.error = ui::tr("Choose another destination state."); return; }
    const auto index = to-GraphCanvas::firstState;
    if (!from) {
        if (graph.at("initial") != states.at(index).at("name")) change("state.entry",{{"index",index}});
        return;
    }
    const auto& parameters = root->at("parameters");
    if (parameters.empty()) { w.error = ui::tr("Add a parameter first."); return; }
    const auto condition = static_cast<std::size_t>(w.newCondition) < parameters.size() ?
        static_cast<std::size_t>(w.newCondition) : 0;
    Json edge{{"to",states.at(index).at("name")},{"blendSeconds",.2},
              {"conditions",Json::array({firstCondition(parameters.at(condition))})}};
    if (from != 1) edge["from"] = states.at(from-GraphCanvas::firstState).at("name");
    if (change("transition.add",{{"fields",edge},{"any",from == 1}})) {
        const auto& updated = graphAt(*doc.data(),w.layer);
        const auto current = visibleEdges(updated);
        const auto indexOfEdge = std::count_if(current.begin(),current.end(),[](const auto& e) {
            return e.table == "transitions";
        });
        w.canvas.selectedEdge = static_cast<Id>(indexOfEdge);
        w.canvas.selectedNode = ui::noGraphId;
        w.inspector = Inspector::Transition;
    }
}

void GraphPanel::disconnect(const EdgeRef& ref) {
    if (ref.table != "transitions") { w.error = ui::tr("Timeline and signal routes are read-only."); return; }
    if (change("transition.remove",{{"index",ref.index}})) {
        w.canvas.selectedEdge = ui::noGraphId;
        w.inspector = Inspector::Layer;
    }
}

void GraphPanel::stateInspector(const Json& graph, std::size_t node) {
    const auto& states = graph.at("states");
    const bool any = node == 1;
    ImGui::SeparatorText(ui::tr(any ? "Any State" : "State Properties"));
    if (!any) {
        const auto index = node-GraphCanvas::firstState;
        const auto& row = states.at(index);
        auto name = row.at("name").get<std::string>();
        if (ui::inputText(ui::tr("Name"),name,ImGuiInputTextFlags_EnterReturnsTrue)) patch("state",index,{{"name",name}});
        observe("state.rename");
        int clip = row.at("clip").get<int>();
        if (doc.model()) {
            const auto& clips = doc.model()->animations;
            const auto title = std::to_string(clip)+"  "+clips.at(static_cast<std::size_t>(clip)).name;
            if (ImGui::BeginCombo(ui::tr("Motion"),title.c_str())) {
                for (std::size_t i=0; i<clips.size(); ++i) {
                    const auto label = std::to_string(i)+"  "+clips[i].name;
                    if (ImGui::Selectable(label.c_str(),static_cast<std::size_t>(clip) == i))
                        patch("state",index,{{"clip",i}});
                    observe("state.clip."+std::to_string(i));
                }
                ImGui::EndCombo();
            }
        } else if (ImGui::InputInt(ui::tr("Motion"),&clip)) patch("state",index,{{"clip",clip}});
        observe("state.clip");
        float speed = row.value("editorPlaybackRate",1.F);
        if (scalar(ui::tr("Preview Speed"),"state.rate",speed,.05F,4.F)) patch("state",index,{{"editorPlaybackRate",speed}},"rate");
        endGesture();
        bool loop = row.value("loop",true);
        if (ImGui::Checkbox(ui::tr("Loop"),&loop)) patch("state",index,{{"loop",loop}});
        observe("state.loop");
        if (row.at("name")==graph.at("initial")) ImGui::TextDisabled("%s",ui::tr("Default State"));
        if (button("Delete State","state.remove",Style::Danger,states.size()<2) &&
            change("state.remove",{{"index",index}})) {
            w.canvas = {};
            w.inspector = Inspector::Layer;
        }
    } else ImGui::TextWrapped("%s",ui::tr("Any State checks these conditions on every state except the destination."));

    ImGui::SeparatorText(ui::tr("Transition"));
    ImGui::TextDisabled("%s",ui::tr("Drag an output to the destination state input."));
    if (states.size() < 2) { ImGui::TextDisabled("%s",ui::tr("Add another state first.")); return; }
    const auto& params = root->at("parameters");
    if (params.empty()) { ImGui::TextDisabled("%s",ui::tr("Add a parameter first.")); return; }
    if (static_cast<std::size_t>(w.newCondition) >= params.size()) w.newCondition = 0;
    auto param = params.at(w.newCondition).at("name").get<std::string>();
    if (choose(ui::tr("Condition"),params,param))
        for (std::size_t i=0; i<params.size(); ++i) if (params[i].at("name") == param) w.newCondition = static_cast<int>(i);
    observe("new.condition");
}

void GraphPanel::transitionInspector(const Json& graph, const EdgeRef& ref) {
    const auto& edge = graph.at(ref.table).at(ref.index);
    const bool rule = ref.table == "transitions";
    const auto apply = [&](const Json& fields, const std::string& gesture = {}) {
        if (rule) patch("transition",ref.index,fields,gesture);
        else change("timing.patch",{{"index",ref.index},{"fields",fields},{"branch",ref.table == "branches"}},
                    gesture.empty() ? "" : ref.table+std::to_string(ref.index)+gesture);
    };
    ImGui::SeparatorText(rule ? ui::tr("Transition Properties") : ref.table == "timeline" ? ui::tr("Timeline") : ui::tr("Signal Branch"));
    const auto from = anyGroup(edge).empty() ? edge.at("from").get<std::string>() : "Any State";
    ImGui::TextWrapped("%s  ->  %s",from.c_str(),edge.at("to").get_ref<const std::string&>().c_str());
    observe("transition.route");
    float duration = edge.value("blendSeconds",0.F), exitTime = edge.value("afterSeconds",0.F);
    if (scalar(ui::tr("Duration (s)"),"transition.blend",duration,0,10)) apply({{"blendSeconds",duration}},"blend");
    endGesture();
    if (scalar(ui::tr("Exit Time (s)"),"transition.exit",exitTime,0,600)) apply({{"afterSeconds",exitTime}},"exit");
    endGesture();
    if (!rule) return;

    const auto& params = root->at("parameters");
    auto conditions = edge.at("conditions");
    ImGui::SeparatorText(ui::tr("Conditions"));
    int match = edge.value("match","all") == "all" ? 0 : 1;
    if (ui::combo(ui::tr("Match"),&match,"All\0Any\0")) apply({{"match",match ? "any" : "all"}});
    observe("transition.match");
    for (std::size_t i = 0; i < conditions.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        auto& condition = conditions[i];
        const auto id = "condition."+std::to_string(i);
        auto name = condition.at("parameter").get<std::string>();
        if (choose(ui::tr("Parameter"),params,name)) {
            condition.update(firstCondition(parameterNamed(params,name)));
            apply({{"conditions",conditions}});
        }
        observe(id+".name");
        const auto type = parameterNamed(params,name).at("type").get<std::string>();
        if (type != "trigger") {
            const std::string ops[] = {"==","!=",">",">=","<","<="};
            const auto op = condition.value("op","==");
            int index = static_cast<int>(std::find(std::begin(ops),std::end(ops),op)-std::begin(ops));
            if (ui::combo(ui::tr("Operator"),&index,type == "bool" ? "==\0!=\0" : "==\0!=\0>\0>=\0<\0<=\0")) {
                condition["op"] = ops[index];
                apply({{"conditions",conditions}});
            }
            observe(id+".op");
            auto value = condition.at("value");
            if (input(ui::tr("Value"),id+".value",type,value)) {
                condition["value"] = value;
                apply({{"conditions",conditions}},id);
            }
            endGesture();
        } else ImGui::TextDisabled("%s",ui::tr("Trigger  /  Consume once"));
        if (button("Remove Condition",id+".remove",Style::Default,conditions.size() == 1)) {
            conditions.erase(i);
            apply({{"conditions",conditions}});
            ImGui::PopID();
            break;
        }
        ImGui::Separator();
        ImGui::PopID();
    }
    if (button("+ Condition","condition.add",Style::Default,conditions.size() >= 32)) {
        const auto unused = std::find_if(params.begin(),params.end(),[&](const Json& p) {
            return std::none_of(conditions.begin(),conditions.end(),[&](const Json& c) {
                return c.at("parameter") == p.at("name");
            });
        });
        conditions.push_back(firstCondition(unused == params.end() ? params.back() : *unused));
        apply({{"conditions",conditions}});
    }
    ImGui::SameLine();
    if (button("Delete Transition","transition.remove",Style::Danger)) disconnect(ref);
}
}
