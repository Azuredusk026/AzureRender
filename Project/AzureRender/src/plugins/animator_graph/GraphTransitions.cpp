#include "GraphPanel.hpp"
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
    if (to < GraphCanvas::firstState || from == to) { w.error = "请选择不同的目标状态"; return; }
    const auto index = to-GraphCanvas::firstState;
    if (!from) {
        if (graph.at("initial") != states.at(index).at("name")) change("state.entry",{{"index",index}});
        return;
    }
    const auto& parameters = root->at("parameters");
    if (parameters.empty()) { w.error = "请先添加过渡参数"; return; }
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
    if (ref.table != "transitions") { w.error = "时间线和信号边保留原有路由"; return; }
    if (change("transition.remove",{{"index",ref.index}})) {
        w.canvas.selectedEdge = ui::noGraphId;
        w.inspector = Inspector::Layer;
    }
}

void GraphPanel::stateInspector(const Json& graph, std::size_t node) {
    const auto& states = graph.at("states");
    const bool any = node == 1;
    ImGui::SeparatorText(any ? "Any State" : "状态属性");
    std::string from;
    if (!any) {
        const auto index = node-GraphCanvas::firstState;
        const auto& row = states.at(index);
        from = row.at("name").get<std::string>();
        auto name = from;
        if (ui::inputText("名称",name,ImGuiInputTextFlags_EnterReturnsTrue)) patch("state",index,{{"name",name}});
        observe("state.rename");
        int clip = row.at("clip").get<int>();
        if (doc.model()) {
            const auto& clips = doc.model()->animations;
            const auto title = std::to_string(clip)+"  "+clips.at(static_cast<std::size_t>(clip)).name;
            if (ImGui::BeginCombo("片段",title.c_str())) {
                for (std::size_t i=0; i<clips.size(); ++i) {
                    const auto label = std::to_string(i)+"  "+clips[i].name;
                    if (ImGui::Selectable(label.c_str(),static_cast<std::size_t>(clip) == i))
                        patch("state",index,{{"clip",i}});
                    observe("state.clip."+std::to_string(i));
                }
                ImGui::EndCombo();
            }
        } else if (ImGui::InputInt("片段",&clip)) patch("state",index,{{"clip",clip}});
        observe("state.clip");
        float speed = row.value("editorPlaybackRate",1.F);
        if (scalar("预览速度","state.rate",speed,.05F,4.F)) patch("state",index,{{"editorPlaybackRate",speed}},"rate");
        endGesture();
        bool loop = row.value("loop",true);
        if (ImGui::Checkbox("循环",&loop)) patch("state",index,{{"loop",loop}});
        observe("state.loop");
        const bool entry = row.at("name") == graph.at("initial");
        if (button(entry ? "默认入口" : "设为默认","state.entry",Style::Default,entry))
            change("state.entry",{{"index",index}});
        ImGui::SameLine();
        if (button("删除状态","state.remove",Style::Danger,states.size()<2) &&
            change("state.remove",{{"index",index}})) {
            w.canvas = {};
            w.inspector = Inspector::Layer;
        }
    } else ImGui::TextWrapped("在每个来源状态检查同一组条件。目标自身不触发。");

    ImGui::SeparatorText("添加过渡");
    if (states.size() < 2) { ImGui::TextDisabled("请先添加第二个状态"); return; }
    const auto& params = root->at("parameters");
    if (params.empty()) { ImGui::TextDisabled("请先在左栏添加参数"); return; }
    if (static_cast<std::size_t>(w.destination) >= states.size() ||
        states.at(w.destination).at("name") == from) w.destination = states.front().at("name") == from ? 1 : 0;
    auto target = states.at(w.destination).at("name").get<std::string>();
    if (choose("目标",states,target,from))
        for (std::size_t i=0; i<states.size(); ++i) if (states[i].at("name") == target) w.destination = static_cast<int>(i);
    observe("new.target");
    if (static_cast<std::size_t>(w.newCondition) >= params.size()) w.newCondition = 0;
    auto param = params.at(w.newCondition).at("name").get<std::string>();
    if (choose("条件",params,param))
        for (std::size_t i=0; i<params.size(); ++i) if (params[i].at("name") == param) w.newCondition = static_cast<int>(i);
    observe("new.condition");
    if (button("+ 过渡","transition.add",Style::Primary))
        connect(static_cast<Id>(node),GraphCanvas::firstState+static_cast<Id>(w.destination));
}

void GraphPanel::transitionInspector(const Json& graph, const EdgeRef& ref) {
    const auto& edge = graph.at(ref.table).at(ref.index);
    const bool rule = ref.table == "transitions";
    const auto apply = [&](const Json& fields, const std::string& gesture = {}) {
        if (rule) patch("transition",ref.index,fields,gesture);
        else change("timing.patch",{{"index",ref.index},{"fields",fields},{"branch",ref.table == "branches"}},
                    gesture.empty() ? "" : ref.table+std::to_string(ref.index)+gesture);
    };
    ImGui::SeparatorText(rule ? "过渡属性" : ref.table == "timeline" ? "时间线" : "信号分支");
    auto from = edge.at("from").get<std::string>(), to = edge.at("to").get<std::string>();
    if (anyGroup(edge).empty()) {
        if (choose("来源",graph.at("states"),from,to)) apply({{"from",from}});
        observe("transition.from");
    } else ImGui::TextDisabled("Any State");
    if (choose("目标",graph.at("states"),to,anyGroup(edge).empty() ? from : std::string{})) apply({{"to",to}});
    observe("transition.to");
    float duration = edge.value("blendSeconds",0.F), exitTime = edge.value("afterSeconds",0.F);
    if (scalar("混合 (秒)","transition.blend",duration,0,10)) apply({{"blendSeconds",duration}},"blend");
    endGesture();
    if (scalar("退出 (秒)","transition.exit",exitTime,0,600)) apply({{"afterSeconds",exitTime}},"exit");
    endGesture();
    if (!rule) return;

    const auto& params = root->at("parameters");
    auto conditions = edge.at("conditions");
    ImGui::SeparatorText("条件");
    int match = edge.value("match","all") == "all" ? 0 : 1;
    if (ui::combo("匹配",&match,"全部成立\0任意成立\0")) apply({{"match",match ? "any" : "all"}});
    observe("transition.match");
    for (std::size_t i = 0; i < conditions.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        auto& condition = conditions[i];
        const auto id = "condition."+std::to_string(i);
        auto name = condition.at("parameter").get<std::string>();
        if (choose("参数",params,name)) {
            condition.update(firstCondition(parameterNamed(params,name)));
            apply({{"conditions",conditions}});
        }
        observe(id+".name");
        const auto type = parameterNamed(params,name).at("type").get<std::string>();
        if (type != "trigger") {
            const std::string ops[] = {"==","!=",">",">=","<","<="};
            const auto op = condition.value("op","==");
            int index = static_cast<int>(std::find(std::begin(ops),std::end(ops),op)-std::begin(ops));
            if (ui::combo("比较",&index,type == "bool" ? "==\0!=\0" : "==\0!=\0>\0>=\0<\0<=\0")) {
                condition["op"] = ops[index];
                apply({{"conditions",conditions}});
            }
            observe(id+".op");
            auto value = condition.at("value");
            if (input("值",id+".value",type,value)) {
                condition["value"] = value;
                apply({{"conditions",conditions}},id);
            }
            endGesture();
        } else ImGui::TextDisabled("Trigger   /   消耗一次");
        if (button("移除条件",id+".remove",Style::Default,conditions.size() == 1)) {
            conditions.erase(i);
            apply({{"conditions",conditions}});
            ImGui::PopID();
            break;
        }
        ImGui::Separator();
        ImGui::PopID();
    }
    if (button("+ 条件","condition.add",Style::Default,conditions.size() >= 32)) {
        const auto unused = std::find_if(params.begin(),params.end(),[&](const Json& p) {
            return std::none_of(conditions.begin(),conditions.end(),[&](const Json& c) {
                return c.at("parameter") == p.at("name");
            });
        });
        conditions.push_back(firstCondition(unused == params.end() ? params.back() : *unused));
        apply({{"conditions",conditions}});
    }
    ImGui::SameLine();
    if (button("删除过渡","transition.remove",Style::Danger)) disconnect(ref);
}
}
