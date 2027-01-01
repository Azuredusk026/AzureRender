#include "GraphPanel.hpp"
#include "ui/localization/Localization.hpp"
#include "editor/EditorSession.hpp"
#include <algorithm>
#include <set>

namespace azurerender::animator_graph {
using Style = ui::ButtonVariant;
namespace {
constexpr const char* types[] = {"bool","int","float","trigger"};
constexpr const char* typeLabels = "Bool\0Int\0Float\0Trigger\0";

bool renameField(const char* label, std::string& value) {
    return ui::inputText(label,value,ImGuiInputTextFlags_EnterReturnsTrue);
}
}

void GraphPanel::endGesture() {
    if (ImGui::IsItemDeactivatedAfterEdit()) session.edits().endContinuousEdit();
}

bool GraphPanel::scalar(const char* label, const std::string& id, float& value, float lo, float hi) {
    const bool result = ImGui::DragFloat(label,&value,hi <= 4 ? .01F : .02F,lo,hi,"%.3f",ImGuiSliderFlags_AlwaysClamp);
    observe(id);
    return result;
}

bool GraphPanel::input(const char* label, const std::string& key, const std::string& type, Json& value) {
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
        changed = ui::button(ui::tr("Trigger"));
        if (changed) value = true;
    }
    observe(key);
    return changed;
}

void GraphPanel::layers() {
    ImGui::TextUnformatted(ui::tr("Layers"));
    ImGui::SameLine();
    if (button("+ Layer","layer.add",Style::Toolbar,layerCount(*root) >= 8)) {
        std::string name;
        for (int i=1; ; ++i) {
            name = "Layer "+std::to_string(i);
            std::size_t j=1;
            while (j < layerCount(*root) && layerName(*root,j) != name) ++j;
            if (j == layerCount(*root)) break;
        }
        if (change("layer.add",{{"fields",{{"id",name}}}})) w.selectLayer(layerCount(*root));
    }
    ImGui::Separator();
    for (std::size_t i=0; i<layerCount(*root); ++i) {
        const auto name = layerName(*root,i);
        ImGui::PushID(static_cast<int>(i));
        if (ImGui::Selectable(name.c_str(),i == w.layer,0,{0,ImGui::GetFrameHeight()})) w.selectLayer(i);
        observe("layer."+std::to_string(i));
        if (ImGui::IsItemHovered() && i) {
            const auto& layer = root->at("graphLayers").at(i-1);
            ImGui::SetTooltip("%s   %.2f",layer.value("blendMode","override").c_str(),layer.value("weight",1.));
        }
        ImGui::PopID();
    }
}

void GraphPanel::parameters() {
    if (revision != doc.revision()) return;
    ImGui::Spacing();
    ImGui::SeparatorText(ui::tr("Parameters  /  Preview"));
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
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s  ·  %s",name.c_str(),type.c_str());
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1);
        auto val = doc.preview()->values().at(name);
        if (input("##preview","value."+key,type,val)) run("animator.input",{{"values",{{name,val}}}});
        ImGui::PopID();
    }
    ImGui::SetNextItemWidth(-1);
    ui::inputText("##parameter-name",w.newParameter);
    observe("parameter.name");
    ImGui::SetNextItemWidth(104*ui.dpi);
    ui::combo("##type",&w.newType,typeLabels);
    observe("parameter.type");
    ImGui::SameLine();
    if (button("+ Parameter","parameter.add",Style::Default,w.newParameter.empty())) {
        if (change("parameter.add",{{"fields",{{"name",w.newParameter},{"type",types[w.newType]}}}})) {
            w.newParameter.clear();
            w.inspector = Inspector::Parameter;
            w.parameter = parameters.size();
            w.newCondition = static_cast<int>(w.parameter);
        }
    }
    ImGui::TextDisabled("%s",ui::tr("Enter a name and choose a type."));
    ImGui::Spacing();
    ImGui::SeparatorText(ui::tr("States"));
    ImGui::SetNextItemWidth(-1);
    ui::inputText("##state",w.newState);
    observe("state.name");
    if (button("+ State","state.add",Style::Default,w.newState.empty())) {
        const auto count = graphAt(*root,w.layer).at("states").size();
        if (change("state.add",{{"fields",{{"name",w.newState}}}})) {
            w.newState.clear();
            w.canvas.selectedNode = static_cast<ui::NodeGraphId>(count)+GraphCanvas::firstState;
            w.canvas.selectedEdge = ui::noGraphId;
            w.canvas.focus = ui::GraphFocus::FitAll;
            w.inspector = Inspector::State;
        }
    }
    ImGui::TextDisabled("%s",ui::tr("Use Group/State to group states."));
}

void GraphPanel::inspector(const GraphCanvas& diagram) {
    ImGui::PushItemWidth(std::max(76*ui.dpi,ImGui::GetContentRegionAvail().x-108*ui.dpi));
    const auto& graph = graphAt(*root,w.layer);
    const auto node = w.canvas.selectedNode, edge = w.canvas.selectedEdge;
    if (w.inspector == Inspector::Transition && edge && edge <= diagram.edges.size())
        transitionInspector(graph,diagram.edges.at(edge-1));
    else if (w.inspector == Inspector::State && node > 0 && node < diagram.data.nodes.size())
        stateInspector(graph,node);
    else if (w.inspector == Inspector::Parameter && w.parameter < root->at("parameters").size())
        parameterInspector();
    else layerInspector();
    ImGui::PopItemWidth();

    ImGui::Spacing();
    ImGui::SeparatorText(ui::tr("Transitions"));
    if (diagram.edges.empty()) ImGui::TextDisabled("%s",ui::tr("Drag from an output to a state input."));
    for (std::size_t i=0; i<diagram.edges.size(); ++i) {
        const auto& ref = diagram.edges[i];
        const auto& row = graph.at(ref.table).at(ref.index);
        const auto from = anyGroup(row).empty() ? row.at("from").get<std::string>() : "Any State";
        const auto name = from+"  ->  "+row.at("to").get<std::string>();
        ImGui::PushID(static_cast<int>(i));
        if (ImGui::Selectable(name.c_str(),edge == i+1)) {
            w.canvas.selectedNode = ui::noGraphId;
            w.canvas.selectedEdge = static_cast<ui::NodeGraphId>(i+1);
            w.inspector = Inspector::Transition;
        }
        observe("edge."+std::to_string(i));
        ImGui::PopID();
    }
}

void GraphPanel::parameterInspector() {
    ImGui::SeparatorText(ui::tr("Parameter"));
    const auto& row = root->at("parameters").at(w.parameter);
    auto name = row.at("name").get<std::string>();
    const auto type = row.at("type").get<std::string>();
    if (renameField(ui::tr("Name"),name)) patch("parameter",w.parameter,{{"name",name}});
    observe("parameter.rename");
    int kind = static_cast<int>(std::find(std::begin(types),std::end(types),type)-std::begin(types));
    if (ui::combo(ui::tr("Type"),&kind,typeLabels)) patch("parameter",w.parameter,{{"type",types[kind]}});
    observe("parameter.kind");
    if (type != "trigger") {
        auto value = row.at("default");
        if (input(ui::tr("Default"),"parameter.default",type,value)) patch("parameter",w.parameter,{{"default",value}},"default");
        endGesture();
    } else ImGui::TextDisabled("%s",ui::tr("A transition consumes the trigger."));
    if (button("Delete Parameter","parameter.remove",Style::Danger))
        change("parameter.remove",{{"index",w.parameter}});
}

void GraphPanel::layerInspector() {
    ImGui::SeparatorText(ui::tr("Layer Properties"));
    if (!w.layer) {
        ImGui::TextUnformatted(ui::tr("Base Layer"));
        ImGui::TextDisabled("%s",ui::tr("Select another layer to adjust blending and masks."));
        ImGui::Text(ui::tr("States  %zu     Layers  %zu"),root->at("states").size(),layerCount(*root));
        if (doc.model()) {
            ImGui::Text(ui::tr("Joints  %zu     Clips  %zu"),doc.model()->jointNodes.size(),doc.model()->animations.size());
            ImGui::TextDisabled("%s",doc.node().c_str());
        }
        return;
    }
    const auto& row = root->at("graphLayers").at(w.layer-1);
    auto name = layerName(*root,w.layer);
    if (renameField(ui::tr("Layer Name"),name)) patch("layer",0,{{"id",name}});
    observe("layer.rename");
    float weight = row.value("weight",1.F);
    if (scalar(ui::tr("Weight"),"layer.weight",weight,0,1)) patch("layer",0,{{"weight",weight}},"weight");
    endGesture();
    int mode = row.value("blendMode","override") == "additive" ? 1 : 0;
    if (ui::combo(ui::tr("Blending"),&mode,"Override\0Additive\0"))
        patch("layer",0,{{"blendMode",mode ? "additive" : "override"}});
    observe("layer.mode");
    if (mode) {
        float ref = row.value("referenceSeconds",0.F);
        if (scalar(ui::tr("Reference (s)"),"layer.reference",ref,0,600)) patch("layer",0,{{"referenceSeconds",ref}},"reference");
        endGesture();
    }
    if (button("Move Up","layer.up",Style::Default,w.layer == 1) && change("layer.move",{{"index",w.layer-1}}))
        w.selectLayer(w.layer-1);
    ImGui::SameLine();
    if (button("Move Down","layer.down",Style::Default,w.layer+1 == layerCount(*root)) &&
        change("layer.move",{{"index",w.layer+1}})) w.selectLayer(w.layer+1);
    ImGui::SameLine();
    if (button("Delete Layer","layer.remove",Style::Danger) && change("layer.remove",Json::object())) w.selectLayer(0);

    ImGui::SeparatorText(ui::tr("Avatar Mask"));
    auto mask = row.value("mask",Json::array());
    if (mask.empty()) ImGui::TextDisabled("%s",ui::tr("Full Body"));
    for (std::size_t i=0; i<mask.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        ImGui::TextWrapped("%s",mask[i].at("path").get_ref<const std::string&>().c_str());
        float v = mask[i].value("weight",1.F);
        const auto key = std::to_string(i);
        if (scalar("##weight","mask.weight."+key,v,0,1)) {
            mask[i]["weight"] = v;
            patch("layer",0,{{"mask",mask}},"mask."+key);
        }
        endGesture();
        ImGui::SameLine();
        if (button("Remove","mask.remove."+key)) {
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
    const auto hint=paths.empty() ? ui::tr("Bind a rigged model first") : available ? ui::tr("Select Bone…") : ui::tr("All bones added");
    ImGui::BeginDisabled(!available);
    if (ImGui::BeginCombo(ui::tr("Bone Path"),w.maskPath.empty() ? hint : w.maskPath.c_str())) {
        for (std::size_t i=0;i<paths.size();++i) {
            if (assigned.count(paths[i])) continue;
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(paths[i].c_str(),paths[i]==w.maskPath)) w.maskPath=paths[i];
            if (ImGui::IsItemVisible()) observe("mask.option."+std::to_string(i));
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    observe("mask.path");
    ImGui::EndDisabled();
    if (button("Add to Mask","mask.add",Style::Default,w.maskPath.empty())) {
        mask.push_back({{"path",w.maskPath},{"weight",1.}});
        if (patch("layer",0,{{"mask",mask}})) w.maskPath.clear();
    }
}
}
