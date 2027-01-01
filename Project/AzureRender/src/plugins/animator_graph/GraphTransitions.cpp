#include "GraphPanel.hpp"
#include "ui/localization/Localization.hpp"
#include <algorithm>

namespace azurerender::animator_graph {
using Style = ui::ButtonVariant;
namespace {
using Id = ui::NodeGraphId;

bool chooseParameter(const Json& choices, std::string& name) {
    bool changed = false;
    if (ImGui::BeginCombo("##parameter",name.c_str())) {
        for (const auto& row : choices) {
            const auto& value = row.at("name").get_ref<const std::string&>();
            if (ImGui::Selectable(value.c_str(),value == name)) { name = value; changed = true; }
            hint(value.c_str());
        }
        ImGui::EndCombo();
    }
    hint(name.c_str());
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
    if (to < GraphCanvas::firstState || from == to) { w.error = caption("Choose another destination state.","請選擇其他目標狀態。"); return; }
    const auto index = to-GraphCanvas::firstState;
    if (!from) {
        if (graph.at("initial") != states.at(index).at("name")) change("state.entry",{{"index",index}});
        return;
    }
    const auto& parameters = root->at("parameters");
    if (parameters.empty()) { w.error = caption("Add a parameter first.","請先新增參數。"); return; }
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
    if (ref.table != "transitions") { w.error = caption("Timeline and signal routes are read-only.","時間軸與信號分支的連線為唯讀。"); return; }
    if (change("transition.remove",{{"index",ref.index}})) {
        w.canvas.selectedEdge = ui::noGraphId;
        w.inspector = Inspector::Layer;
    }
}

void GraphPanel::stateInspector(const Json& graph, std::size_t node) {
    const auto& states = graph.at("states");
    const bool any = node == 1;
    ImGui::SeparatorText(any ? caption("Any State","任意狀態") : caption("State Properties","狀態屬性"));
    if (!any) {
        if (!beginProperties("##state")) return;
        const auto index = node-GraphCanvas::firstState;
        const auto& row = states.at(index);
        auto name = row.at("name").get<std::string>();
        field(ui::tr("Name"),"state.rename");
        if (ui::inputText("##name",name,ImGuiInputTextFlags_EnterReturnsTrue)) patch("state",index,{{"name",name}});
        observe("state.rename");
        hint(caption("Press Enter to rename this state.","按 Enter 重新命名狀態。"));
        field(caption("Motion","動畫片段"),"state.clip");
        int clip = row.at("clip").get<int>();
        if (doc.model()) {
            const auto& clips = doc.model()->animations;
            const auto title = std::to_string(clip)+"  "+clips.at(static_cast<std::size_t>(clip)).name;
            if (ImGui::BeginCombo("##motion",title.c_str())) {
                for (std::size_t i=0; i<clips.size(); ++i) {
                    const auto label = std::to_string(i)+"  "+clips[i].name;
                    if (ImGui::Selectable(label.c_str(),static_cast<std::size_t>(clip) == i))
                        patch("state",index,{{"clip",i}});
                    observe("state.clip."+std::to_string(i));
                    hint(label.c_str());
                }
                ImGui::EndCombo();
            }
            hint(title.c_str());
        } else if (ImGui::InputInt("##motion",&clip)) patch("state",index,{{"clip",clip}});
        observe("state.clip");
        float speed = row.value("editorPlaybackRate",1.F);
        if (scalar(caption("Preview Speed","預覽速度"),"state.rate",speed,.05F,4.F)) patch("state",index,{{"editorPlaybackRate",speed}},"rate");
        endGesture();
        bool loop = row.value("loop",true);
        field(ui::tr("Loop"),"state.loop");
        if (ImGui::Checkbox("##loop",&loop)) patch("state",index,{{"loop",loop}});
        observe("state.loop");
        ImGui::EndTable();
        if (row.at("name")==graph.at("initial")) ImGui::TextDisabled("%s",caption("Default State","預設狀態"));
        if (button(caption("Delete State","刪除狀態"),"state.remove",
                   states.size()<2 ? caption("A layer requires at least one state.","每個圖層至少需要一個狀態。") :
                                     caption("Remove this state and its transitions.","刪除此狀態及相關轉場。"),Style::Danger,states.size()<2) &&
            change("state.remove",{{"index",index}})) {
            w.canvas = {};
            w.inspector = Inspector::Layer;
        }
    } else ImGui::TextWrapped("%s",caption("Any State checks these conditions on every state except the destination.","任意狀態會檢查目標以外的所有狀態。"));

    ImGui::SeparatorText(caption("New Transition","新增轉場"));
    if (states.size() < 2) { ImGui::TextDisabled("%s",caption("Add another state first.","請先新增另一個狀態。")); return; }
    const auto& params = root->at("parameters");
    if (params.empty()) { ImGui::TextDisabled("%s",caption("Add a parameter first.","請先新增參數。")); return; }
    ImGui::TextWrapped("%s",caption("Drag an output to the destination state input.","從輸出端拖曳至目標狀態的輸入端。"));
    if (!beginProperties("##new-transition")) return;
    if (static_cast<std::size_t>(w.newCondition) >= params.size()) w.newCondition = 0;
    auto param = params.at(w.newCondition).at("name").get<std::string>();
    field(caption("Condition","條件"),"new.condition");
    if (chooseParameter(params,param))
        for (std::size_t i=0; i<params.size(); ++i) if (params[i].at("name") == param) w.newCondition = static_cast<int>(i);
    observe("new.condition");
    ImGui::EndTable();
}

void GraphPanel::transitionInspector(const Json& graph, const EdgeRef& ref) {
    const auto& edge = graph.at(ref.table).at(ref.index);
    const bool rule = ref.table == "transitions";
    const auto apply = [&](const Json& fields, const std::string& gesture = {}) {
        if (rule) patch("transition",ref.index,fields,gesture);
        else change("timing.patch",{{"index",ref.index},{"fields",fields},{"branch",ref.table == "branches"}},
                    gesture.empty() ? "" : ref.table+std::to_string(ref.index)+gesture);
    };
    ImGui::SeparatorText(rule ? caption("Transition Properties","轉場屬性") : ref.table == "timeline" ? ui::tr("Timeline") : caption("Signal Branch","信號分支"));
    const auto from = anyGroup(edge).empty() ? edge.at("from").get<std::string>() : caption("Any State","任意狀態");
    ImGui::TextWrapped("%s  ->  %s",from.c_str(),edge.at("to").get_ref<const std::string&>().c_str());
    observe("transition.route");
    float duration = edge.value("blendSeconds",0.F), exitTime = edge.value("afterSeconds",0.F);
    if (!beginProperties("##timing")) return;
    if (scalar(caption("Duration (s)","持續時間（秒）"),"transition.blend",duration,0,10)) apply({{"blendSeconds",duration}},"blend");
    endGesture();
    if (scalar(caption("Exit Time (s)","退出時間（秒）"),"transition.exit",exitTime,0,600)) apply({{"afterSeconds",exitTime}},"exit");
    endGesture();
    ImGui::EndTable();
    if (!rule) return;

    const auto& params = root->at("parameters");
    auto conditions = edge.at("conditions");
    ImGui::SeparatorText(caption("Conditions","條件"));
    if (!beginProperties("##conditions")) return;
    field(caption("Match","符合"),"transition.match");
    int match = edge.value("match","all") == "all" ? 0 : 1;
    const char* modes[]={caption("All","全部條件"),caption("Any","任一條件")};
    if (ImGui::Combo("##match",&match,modes,IM_ARRAYSIZE(modes))) apply({{"match",match ? "any" : "all"}});
    observe("transition.match");
    ImGui::EndTable();
    for (std::size_t i = 0; i < conditions.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        auto& condition = conditions[i];
        const auto id = "condition."+std::to_string(i);
        auto name = condition.at("parameter").get<std::string>();
        if (!beginProperties("##condition")) { ImGui::PopID(); continue; }
        field(caption("Parameter","參數"),id+".name");
        if (chooseParameter(params,name)) {
            condition.update(firstCondition(parameterNamed(params,name)));
            apply({{"conditions",conditions}});
        }
        observe(id+".name");
        const auto type = parameterNamed(params,name).at("type").get<std::string>();
        if (type != "trigger") {
            const std::string ops[] = {"==","!=",">",">=","<","<="};
            const auto op = condition.value("op","==");
            int index = static_cast<int>(std::find(std::begin(ops),std::end(ops),op)-std::begin(ops));
            field(caption("Operator","比較方式"),id+".op");
            const char* choices[]={caption("Equals","等於"),caption("Not Equal","不等於"),caption("Greater","大於"),
                                   caption("Greater or Equal","大於或等於"),caption("Less","小於"),caption("Less or Equal","小於或等於")};
            if (ImGui::Combo("##compare",&index,choices,type=="bool" ? 2 : IM_ARRAYSIZE(choices))) {
                condition["op"] = ops[index];
                apply({{"conditions",conditions}});
            }
            observe(id+".op");
            auto value = condition.at("value");
            field(ui::tr("Value"),id+".value");
            if (input(id+".value",type,value)) {
                condition["value"] = value;
                apply({{"conditions",conditions}},id);
            }
            endGesture();
        }
        ImGui::EndTable();
        if (type=="trigger") ImGui::TextDisabled("%s",caption("Trigger once","觸發一次"));
        if (button(caption("Remove Condition","移除條件"),id+".remove",
                   conditions.size()==1 ? caption("A transition needs at least one condition.","每個轉場至少需要一個條件。") :
                                          caption("Remove this condition.","移除此條件。"),Style::Default,conditions.size()==1)) {
            conditions.erase(i);
            apply({{"conditions",conditions}});
            ImGui::PopID();
            break;
        }
        ImGui::Separator();
        ImGui::PopID();
    }
    if (button(caption("+ Condition","+ 條件"),"condition.add",
               conditions.size()>=32 ? caption("A transition supports up to 32 conditions.","每個轉場最多支援 32 個條件。") :
                                       caption("Add a condition to this transition.","為此轉場新增條件。"),Style::Default,conditions.size()>=32)) {
        const auto unused = std::find_if(params.begin(),params.end(),[&](const Json& p) {
            return std::none_of(conditions.begin(),conditions.end(),[&](const Json& c) {
                return c.at("parameter") == p.at("name");
            });
        });
        conditions.push_back(firstCondition(unused == params.end() ? params.back() : *unused));
        apply({{"conditions",conditions}});
    }
    const char* remove=caption("Delete Transition","刪除轉場");
    ui::nextToolbarItem(ui::buttonWidth(remove));
    if (button(remove,"transition.remove",caption("Disconnect these states.","中斷這兩個狀態的連線。"),Style::Danger)) disconnect(ref);
}
}
