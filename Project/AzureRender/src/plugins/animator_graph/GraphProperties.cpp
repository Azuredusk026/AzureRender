#include "GraphPanel.hpp"
#include "ui/localization/Localization.hpp"
#include "editor/EditorSession.hpp"
#include <algorithm>
#include <set>

namespace azurerender::animator_graph {
using Style = ui::ButtonVariant;
namespace {
constexpr const char* types[] = {"bool","int","float","trigger"};
bool typePicker(int& current) {
    const char* labels[]={caption("Boolean","布林值"),caption("Integer","整數"),caption("Float","浮點數"),ui::tr("Trigger")};
    return ImGui::Combo("##type",&current,labels,IM_ARRAYSIZE(labels));
}
}

bool GraphPanel::beginProperties(const char* id) const {
    if (!ImGui::BeginTable(id,2,ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings |
                                ImGuiTableFlags_NoPadOuterX)) return false;
    ImGui::TableSetupColumn("##label",ImGuiTableColumnFlags_WidthStretch,.34F);
    ImGui::TableSetupColumn("##value",ImGuiTableColumnFlags_WidthStretch,.66F);
    return true;
}

void GraphPanel::field(const char* title, const std::string& key) const {
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::AlignTextToFramePadding();
    ImGui::TextWrapped("%s",title);
    observe(key+".label");
    ImGui::TableSetColumnIndex(1);
    ImGui::SetNextItemWidth(-1);
}

void GraphPanel::endGesture() {
    if (ImGui::IsItemDeactivatedAfterEdit()) session.edits().endContinuousEdit();
}

bool GraphPanel::scalar(const char* label, const std::string& id, float& value, float lo, float hi) {
    field(label,id);
    const bool result = ImGui::DragFloat(("##"+id).c_str(),&value,hi <= 4 ? .01F : .02F,lo,hi,"%.3f",ImGuiSliderFlags_AlwaysClamp);
    observe(id);
    return result;
}

bool GraphPanel::input(const std::string& key, const std::string& type, Json& value) {
    constexpr const char* label="##value";
    bool changed = false;
    if (type == "bool") {
        bool v = value.get<bool>();
        changed = ImGui::Checkbox(label,&v);
        if (changed) value = v;
    } else if (type == "int") {
        int v = value.get<int>();
        changed = ImGui::DragInt(label,&v,.1F);
        if (changed) value = v;
    } else if (type == "float") {
        float v = value.get<float>();
        changed = ImGui::DragFloat(label,&v,.01F);
        if (changed) value = v;
    } else {
        changed = ui::button(ui::tr("Trigger"),{Style::Default,false,false,caption("Send the trigger once to the preview.","向預覽發送一次觸發信號。")});
        if (changed) value = true;
    }
    observe(key);
    return changed;
}

void GraphPanel::addLayer() {
    std::string name;
    for (int i=1; ; ++i) {
        name = "Layer "+std::to_string(i);
        std::size_t j=1;
        while (j < layerCount(*root) && layerName(*root,j) != name) ++j;
        if (j == layerCount(*root)) break;
    }
    if (change("layer.add",{{"fields",{{"id",name}}}})) w.selectLayer(layerCount(*root));
}

void GraphPanel::layers() {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(caption("Layers","圖層"));
    ImGui::SameLine();
    const bool full=layerCount(*root)>=8;
    if (button(caption("+ Layer","+ 圖層"),"layer.add",
               full ? caption("A controller supports up to eight layers.","控制器最多支援八個圖層。") :
                      caption("Add a new animation layer.","新增動畫圖層。"),Style::Toolbar,full)) addLayer();
    ImGui::Separator();
    for (std::size_t i=0; i<layerCount(*root); ++i) {
        const auto name = i ? layerName(*root,i) : caption("Base Layer","基礎圖層");
        ImGui::PushID(static_cast<int>(i));
        if (ImGui::Selectable(name.c_str(),i == w.layer,0,{0,ImGui::GetFrameHeight()})) w.selectLayer(i);
        observe("layer."+std::to_string(i));
        if (ImGui::IsItemHovered() && i) {
            const auto& layer = root->at("graphLayers").at(i-1);
            const auto* mode=layer.value("blendMode","override")=="additive" ? caption("Additive","疊加") : caption("Override","覆寫");
            ImGui::SetTooltip("%s   ·   %s   %.2f",name.c_str(),mode,layer.value("weight",1.));
        }
        ImGui::PopID();
    }
}

void GraphPanel::parameters() {
    if (revision != doc.revision()) return;
    ImGui::Spacing();
    ImGui::SeparatorText(caption("Parameters","參數"));
    const auto& parameters = root->at("parameters");
    for (std::size_t i=0; i<parameters.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        const auto& row = parameters.at(i);
        const auto key = std::to_string(i), name = row.at("name").get<std::string>();
        const auto type = row.at("type").get<std::string>();
        const float width = ImGui::GetContentRegionAvail().x;
        if (ImGui::Selectable(name.c_str(),w.inspector == Inspector::Parameter && w.parameter == i,
                              0,{width*.52F,ImGui::GetFrameHeight()})) {
            w.inspector = Inspector::Parameter;
            w.parameter = i;
            w.canvas.selectedNode = w.canvas.selectedEdge = ui::noGraphId;
        }
        observe("parameter."+key);
        if (ImGui::IsItemHovered()) {
            const char* kind=type=="bool" ? caption("Boolean","布林值") : type=="int" ? caption("Integer","整數") :
                             type=="float" ? caption("Float","浮點數") : ui::tr("Trigger");
            ImGui::SetTooltip("%s  ·  %s",name.c_str(),kind);
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1);
        auto val = doc.preview()->values().at(name);
        if (input("value."+key,type,val)) run("animator.input",{{"values",{{name,val}}}});
        ImGui::PopID();
    }
    if (beginProperties("##new-parameter")) {
        field(ui::tr("Name"),"parameter.name");
        ui::inputText("##parameter-name",w.newParameter);
        observe("parameter.name");
        field(ui::tr("Type"),"parameter.type");
        typePicker(w.newType);
        observe("parameter.type");
        ImGui::EndTable();
    }
    if (button(caption("+ Parameter","+ 參數"),"parameter.add",
               w.newParameter.empty() ? caption("Enter a parameter name.","請輸入參數名稱。") :
                                        caption("Add a parameter of this type.","新增此類型的參數。"),Style::Default,w.newParameter.empty())) {
        if (change("parameter.add",{{"fields",{{"name",w.newParameter},{"type",types[w.newType]}}}})) {
            w.newParameter.clear();
            w.inspector = Inspector::Parameter;
            w.parameter = parameters.size();
            w.newCondition = static_cast<int>(w.parameter);
        }
    }
    ImGui::Spacing();
    ImGui::SeparatorText(caption("States","狀態"));
    if (beginProperties("##new-state")) {
        field(ui::tr("Name"),"state.name");
        ui::inputText("##state",w.newState);
        observe("state.name");
        hint(caption("Use Group/State to group states.","以「群組/狀態」命名可將狀態分組。"));
        ImGui::EndTable();
    }
    if (button(caption("+ State","+ 狀態"),"state.add",
               w.newState.empty() ? caption("Enter a state name.","請輸入狀態名稱。") :
                                    caption("Add this state to the active layer.","將狀態加入目前圖層。"),Style::Default,w.newState.empty())) {
        const auto count = graphAt(*root,w.layer).at("states").size();
        if (change("state.add",{{"fields",{{"name",w.newState}}}})) {
            w.newState.clear();
            w.canvas.selectedNode = static_cast<ui::NodeGraphId>(count)+GraphCanvas::firstState;
            w.canvas.selectedEdge = ui::noGraphId;
            w.canvas.focus = ui::GraphFocus::FitAll;
            w.inspector = Inspector::State;
        }
    }
}

void GraphPanel::inspector(const GraphCanvas& diagram) {
    const auto& graph = graphAt(*root,w.layer);
    const auto node = w.canvas.selectedNode, edge = w.canvas.selectedEdge;
    if (w.inspector == Inspector::Transition && edge && edge <= diagram.edges.size())
        transitionInspector(graph,diagram.edges.at(edge-1));
    else if (w.inspector == Inspector::State && node > 0 && node < diagram.data.nodes.size())
        stateInspector(graph,node);
    else if (w.inspector == Inspector::Parameter && w.parameter < root->at("parameters").size())
        parameterInspector();
    else layerInspector();

    ImGui::Spacing();
    ImGui::SeparatorText(caption("Transitions","轉場"));
    if (diagram.edges.empty()) ImGui::TextWrapped("%s",caption("Drag from an output to a state input.","從輸出端拖曳至狀態輸入端。"));
    for (std::size_t i=0; i<diagram.edges.size(); ++i) {
        const auto& ref = diagram.edges[i];
        const auto& row = graph.at(ref.table).at(ref.index);
        const auto from = anyGroup(row).empty() ? row.at("from").get<std::string>() : caption("Any State","任意狀態");
        const auto name = from+"  ->  "+row.at("to").get<std::string>();
        ImGui::PushID(static_cast<int>(i));
        if (ImGui::Selectable(name.c_str(),edge == i+1)) {
            w.canvas.selectedNode = ui::noGraphId;
            w.canvas.selectedEdge = static_cast<ui::NodeGraphId>(i+1);
            w.inspector = Inspector::Transition;
        }
        observe("edge."+std::to_string(i));
        hint(name.c_str());
        ImGui::PopID();
    }
}

void GraphPanel::parameterInspector() {
    ImGui::SeparatorText(caption("Parameter","參數"));
    const auto& row = root->at("parameters").at(w.parameter);
    auto name = row.at("name").get<std::string>();
    const auto type = row.at("type").get<std::string>();
    if (beginProperties("##parameter")) {
        field(ui::tr("Name"),"parameter.rename");
        if (ui::inputText("##name",name,ImGuiInputTextFlags_EnterReturnsTrue)) patch("parameter",w.parameter,{{"name",name}});
        observe("parameter.rename");
        hint(caption("Press Enter to rename this parameter.","按 Enter 重新命名參數。"));
        field(ui::tr("Type"),"parameter.kind");
        int kind = static_cast<int>(std::find(std::begin(types),std::end(types),type)-std::begin(types));
        if (typePicker(kind)) patch("parameter",w.parameter,{{"type",types[kind]}});
        observe("parameter.kind");
        if (type != "trigger") {
            field(ui::tr("Default"),"parameter.default");
            auto value = row.at("default");
            if (input("parameter.default",type,value)) patch("parameter",w.parameter,{{"default",value}},"default");
            endGesture();
        }
        ImGui::EndTable();
    }
    if (type=="trigger") ImGui::TextWrapped("%s",caption("A transition consumes the trigger.","每個觸發信號僅供一次轉場使用。"));
    if (button(caption("Delete Parameter","刪除參數"),"parameter.remove",
               caption("Delete this parameter if no transition uses it.","刪除未被轉場使用的參數。"),Style::Danger))
        change("parameter.remove",{{"index",w.parameter}});
}

void GraphPanel::layerInspector() {
    ImGui::SeparatorText(caption("Layer Properties","圖層屬性"));
    if (!w.layer) {
        ImGui::TextUnformatted(caption("Base Layer","基礎圖層"));
        ImGui::TextWrapped("%s",caption("Select another layer to adjust blending and masks.","選取其他圖層以調整混合與遮罩。"));
        ImGui::Text(caption("States  %zu     Layers  %zu","狀態  %zu     圖層  %zu"),root->at("states").size(),layerCount(*root));
        if (doc.model()) {
            ImGui::Text(caption("Joints  %zu     Clips  %zu","關節  %zu     片段  %zu"),doc.model()->jointNodes.size(),doc.model()->animations.size());
            ImGui::TextDisabled("%s",doc.node().c_str());
        }
        return;
    }
    const auto& row = root->at("graphLayers").at(w.layer-1);
    if (beginProperties("##layer")) {
        auto name = layerName(*root,w.layer);
        field(ui::tr("Name"),"layer.rename");
        if (ui::inputText("##name",name,ImGuiInputTextFlags_EnterReturnsTrue)) patch("layer",0,{{"id",name}});
        observe("layer.rename");
        hint(caption("Press Enter to rename this layer.","按 Enter 重新命名圖層。"));
        float weight = row.value("weight",1.F);
        if (scalar(caption("Weight","權重"),"layer.weight",weight,0,1)) patch("layer",0,{{"weight",weight}},"weight");
        endGesture();
        field(caption("Blending","混合"),"layer.mode");
        int mode = row.value("blendMode","override") == "additive" ? 1 : 0;
        const char* modes[]={caption("Override","覆寫"),caption("Additive","疊加")};
        if (ImGui::Combo("##mode",&mode,modes,IM_ARRAYSIZE(modes)))
            patch("layer",0,{{"blendMode",mode ? "additive" : "override"}});
        observe("layer.mode");
        if (mode) {
            float ref = row.value("referenceSeconds",0.F);
            if (scalar(caption("Reference (s)","參考時間（秒）"),"layer.reference",ref,0,600))
                patch("layer",0,{{"referenceSeconds",ref}},"reference");
            endGesture();
        }
        ImGui::EndTable();
    }
    if (button(caption("Move Up","上移"),"layer.up",
               w.layer==1 ? caption("The base layer stays first.","基礎圖層固定在首位。") :
                            caption("Evaluate this layer earlier.","讓此圖層提早混合。"),Style::Default,w.layer==1) &&
        change("layer.move",{{"index",w.layer-1}})) { w.selectLayer(w.layer-1); return; }
    ImGui::SameLine();
    const bool last=w.layer+1==layerCount(*root);
    if (button(caption("Move Down","下移"),"layer.down",
               last ? caption("This is the last layer.","這已是最後一個圖層。") :
                      caption("Evaluate this layer later.","讓此圖層延後混合。"),Style::Default,last) &&
        change("layer.move",{{"index",w.layer+1}})) { w.selectLayer(w.layer+1); return; }
    const char* remove=caption("Delete Layer","刪除圖層");
    ui::nextToolbarItem(ui::buttonWidth(remove));
    if (button(remove,"layer.remove",caption("Remove this layer and its states.","移除此圖層和其中的狀態。"),Style::Danger) &&
        change("layer.remove",Json::object())) { w.selectLayer(0); return; }

    ImGui::SeparatorText(caption("Avatar Mask","骨架遮罩"));
    auto mask = row.value("mask",Json::array());
    if (mask.empty()) ImGui::TextDisabled("%s",caption("Full Body","全身"));
    for (std::size_t i=0; i<mask.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        const auto key = std::to_string(i);
        if (beginProperties("##bone")) {
            field(caption("Bone","骨骼"),"mask.bone."+key);
            ImGui::AlignTextToFramePadding();
            ImGui::TextWrapped("%s",mask[i].at("path").get_ref<const std::string&>().c_str());
            float v = mask[i].value("weight",1.F);
            if (scalar(caption("Weight","權重"),"mask.weight."+key,v,0,1)) {
                mask[i]["weight"] = v;
                patch("layer",0,{{"mask",mask}},"mask."+key);
            }
            endGesture();
            ImGui::EndTable();
        }
        if (button(caption("Remove Bone","移除骨骼"),"mask.remove."+key,caption("Remove this bone from the mask.","從遮罩中移除此骨骼。"))) {
            mask.erase(i);
            patch("layer",0,{{"mask",mask.empty() ? Json(nullptr) : mask}});
            ImGui::PopID();
            break;
        }
        ImGui::PopID();
    }
    const auto& paths=doc.paths();
    std::set<std::string> assigned;
    for (const auto& item : mask) assigned.insert(item.at("path").get<std::string>());
    if (assigned.count(w.maskPath) || std::find(paths.begin(),paths.end(),w.maskPath)==paths.end())
        w.maskPath.clear();
    const bool available=std::any_of(paths.begin(),paths.end(),[&](const auto& path){return !assigned.count(path);});
    const auto* prompt=paths.empty() ? caption("Bind a rigged model first","請先綁定帶骨架的模型") :
                       available ? caption("Select Bone…","選取骨骼…") : caption("All bones added","已加入全部骨骼");
    if (beginProperties("##mask")) {
        field(caption("Bone Path","骨骼路徑"),"mask.path");
        ImGui::BeginDisabled(!available);
        if (ImGui::BeginCombo("##path",w.maskPath.empty() ? prompt : w.maskPath.c_str())) {
            for (std::size_t i=0;i<paths.size();++i) {
                if (assigned.count(paths[i])) continue;
                ImGui::PushID(static_cast<int>(i));
                if (ImGui::Selectable(paths[i].c_str(),paths[i]==w.maskPath)) w.maskPath=paths[i];
                if (ImGui::IsItemVisible()) observe("mask.option."+std::to_string(i));
                hint(paths[i].c_str());
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        observe("mask.path");
        hint(w.maskPath.empty() ? prompt : w.maskPath.c_str());
        ImGui::EndDisabled();
        ImGui::EndTable();
    }
    if (button(caption("Add to Mask","加入遮罩"),"mask.add",
               w.maskPath.empty() ? prompt : caption("Add this bone at full weight.","以完整權重加入此骨骼。"),Style::Default,w.maskPath.empty())) {
        mask.push_back({{"path",w.maskPath},{"weight",1.}});
        if (patch("layer",0,{{"mask",mask}})) w.maskPath.clear();
    }
}
}
