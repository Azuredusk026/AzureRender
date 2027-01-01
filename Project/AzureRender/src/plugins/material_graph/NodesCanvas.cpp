#include "GraphPanel.hpp"
#include "runtime/AssetTypeRegistry.hpp"
#include "ui/localization/Localization.hpp"
#include <algorithm>

namespace azurerender::material_graph {
namespace {
using Tone = ui::GraphTone;
ui::GraphPortKind portType(Type type) {
    switch (type) {
    case Type::Number: return ui::GraphPortKind::Number;
    case Type::Color: return ui::GraphPortKind::Color;
    case Type::UV: return ui::GraphPortKind::UV;
    default: return ui::GraphPortKind::Generic;
    }
}

ui::NodeGraphViewData diagramFor(const Graph& graph,const Json& positions) {
    ui::NodeGraphViewData data;
    for (const auto& n:graph.nodes) {
        const auto& type = n.type();
        const auto out = type.output;
        const auto tone = out==Type::Surface ? Tone::Amber : out==Type::UV ? Tone::Violet :
                          out==Type::Number ? Tone::Neutral : Tone::Accent;
        ui::NodeGraphNode node{n.id,ui::tr(type.name.c_str()),ui::tr(label(out)),"#"+std::to_string(n.id),tone};
        if (n.kind=="Constant") {
            const auto rgb = n.fields.at("color").get<Value>();
            node.tint = {rgb[0],rgb[1],rgb[2],1};
        }
        if (const auto p=positions.find(std::to_string(n.id));p!=positions.end())
            node.position=ImVec2{p->at(0).get<float>(),p->at(1).get<float>()};
        if (out!=Type::Surface) node.outputs.push_back({n.id*4,ui::tr(label(out)),portType(out)});
        for (const auto& pin:type.inputs)
            node.inputs.push_back({n.id*4+Id(node.inputs.size()+1),
                std::string(ui::tr(pin.name.c_str()))+"  "+ui::tr(label(pin.type)),portType(pin.type)});
        data.nodes.push_back(std::move(node));
    }
    for (const auto& w:graph.wires) {
        const auto& inputs=graph.node(w.target).type().inputs;
        const auto it=std::find_if(inputs.begin(),inputs.end(),[&](const auto& pin){return pin.name==w.pin;});
        data.edges.push_back({Id(data.edges.size()),w.source,w.target,w.source*4,
                              ui::GraphEdgeStyle::Explicit,false,w.target*4+Id(it-inputs.begin()+1)});
    }
    return data;
}
}

void GraphPanel::disconnect(const Graph& graph,std::size_t edge) {
    if (edge>=graph.wires.size()) return;
    const auto& wire = graph.wires[edge];
    if (run("mg.disconnect",{{"to",wire.target},{"pin",wire.pin},{"revision",doc().revision()}})) {
        canvas_.selectedEdge=ui::noGraphId;
        canvas_.focus=ui::GraphFocus::FitAll;
    }
}

void GraphPanel::diagram(const EditorPanelUi& ui,bool wide) {
    const auto& graph = *doc().graph();
    const auto data = diagramFor(graph,doc().positions());
    ui::NodeGraphEditHooks hooks;
    hooks.revision=doc().revision();
    const auto request=[&](Id from,Id to,Id port) {
        return Json{{"from",from},{"to",to},{"pin",graph.node(to).type().inputs.at(port-to*4-1).name},
                    {"revision",hooks.revision}};
    };
    hooks.validate=[&](Id from,Id,Id to,Id port)->std::string {
        try { doc().validate(session_.context(),graph.changed("connect",request(from,to,port))); }
        catch (const std::exception& e) { return e.what(); }
        return {};
    };
    std::string action;
    Json args;
    hooks.emptyHint=ui::tr("Right-click to create a node.");
    hooks.drawBackgroundContext=[&](ImVec2 graphPos) {
        if (ImGui::IsWindowAppearing()) nodeFilter_.clear();
        std::vector<ui::NodeCreateEntry> entries;
        for (const auto& type:types()) {
            if (type.output==Type::Surface) continue;
            entries.push_back({type.name,ui::tr(type.name.c_str()),ui::tr(label(type.output))});
        }
        if (const auto kind=ui::nodeCreateMenu("##shader-nodes",entries,nodeFilter_)) {
            action="mg.add";
            args={{"kind",*kind},{"position",{graphPos.x,graphPos.y}},{"revision",hooks.revision}};
        }
        ui.observe("mg.context.entries");
        // NodeGraphCanvas appends Frame All (F) to the background menu.
    };
    hooks.removeNodes=[&](const std::vector<Id>& ids) {
        std::vector<Id> removed;
        for (auto id:ids) if (graph.node(id).type().output!=Type::Surface) removed.push_back(id);
        if (removed.empty()) return;
        action="mg.remove-many";
        args={{"nodes",removed},{"revision",hooks.revision}};
    };
    hooks.drawNodeContext=[&](Id id) {
        const auto& node=graph.node(id);
        if (node.type().output==Type::Surface) { ImGui::CloseCurrentPopup(); return; }
        if (ImGui::MenuItem(ui::tr("Duplicate"))) {
            const auto layout=ui::NodeGraphCanvas::layout(data);
            const auto p=layout.nodes.at(&node-graph.nodes.data()).min;
            action="mg.add";
            args={{"kind",node.kind},{"fields",node.fields},{"position",{p.x+32,p.y+32}},
                  {"revision",hooks.revision}};
        }
        ui.observe("mg.context.duplicate");
        std::vector<Id> edges;
        for (const auto& edge:data.edges) if (edge.from==id || edge.to==id) edges.push_back(edge.id);
        if (ImGui::MenuItem(ui::tr("Disconnect All"),nullptr,false,!edges.empty())) hooks.disconnectMany(edges);
        ui.observe("mg.context.disconnect");
        if (ImGui::MenuItem(ui::tr("Delete"),"Del")) hooks.removeNodes({id});
        ui.observe("mg.context.delete");
    };
    hooks.connect=[&](Id from,Id,Id to,Id port) {
        action="mg.connect";
        args=request(from,to,port);
    };
    hooks.disconnectMany=[&](const auto& edges) {
        action="mg.disconnect-many";
        args={{"edges",edges},{"revision",hooks.revision}};
    };
    hooks.arrange=[&](const ui::NodeGraphPlacements& placed) {
        action="mg.arrange";
        args={{"revision",hooks.revision}};
        for (const auto& [id,p]:placed) args["positions"][std::to_string(id)]={p.x,p.y};
    };
    if (ui.observeRect) hooks.observe=[&](ui::GraphPart part,Id id,Id port,ImVec2 p) {
        auto key=std::string("mg.")+ui::graphPartName(part);
        if (part<=ui::GraphPart::Wire) key+="."+std::to_string(id);
        if (part==ui::GraphPart::Input) key+="."+graph.node(id).type().inputs.at(port-id*4-1).name;
        ui.observeRect(key,{p.x-3,p.y-3,6,6});
    };
    canvas_=ui::NodeGraphCanvas::draw("##material-graph",data,canvas_,{0,wide?0:280*ui.dpi},hooks);
    ui.observe("mg.canvas");
    const auto next=graph.next;
    if (!action.empty() && run(action,std::move(args)) && action!="mg.arrange") {
        canvas_.selectedEdge=ui::noGraphId;
        if (action=="mg.add" || action=="mg.remove-many") {
            canvas_.selection.clear();
            canvas_.selectedNode=action=="mg.add" ? next : ui::noGraphId;
        }
        if (doc().positions().empty()) canvas_.focus=ui::GraphFocus::FitAll;
    }
}

void GraphPanel::properties(const EditorPanelUi& ui) {
    if (!doc().graph()) return;
    const auto& graph = *doc().graph();
    const auto it=std::find_if(graph.nodes.begin(),graph.nodes.end(),[&](const auto& n) {
        return n.id==canvas_.selectedNode;
    });
    if (it==graph.nodes.end()) {
        ImGui::TextWrapped("%s",ui::tr("Select a node to edit it. Drag between ports to connect. Alt-click to disconnect."));
        return;
    }
    const Node node = *it;
    ImGui::Text("%s  #%u",ui::tr(node.type().name.c_str()),node.id);
    if (node.type().output==Type::Surface) {
        const bool toon=node.kind=="StylizedToon";
        if (ui::button(ui::tr(toon?"Switch to PBR":"Switch to StylizedToon"))) {
            if (run("mg.output",{{"kind",toon?"PBR":"StylizedToon"}})) canvas_.focus=ui::GraphFocus::FitAll;
            return;
        }
        ui.observe("mg.output");
    }
    ImGui::PushID(int(node.id));
    for (const auto& [key,v]:node.fields.items()) {
        // A continuous patch can replace the current snapshot mid-draw.
        const auto input=doc().graph()->input(node.id,key);
        const char* title=ui::tr(key.c_str());
        if (input) {
            ImGui::TextDisabled("%s  <-  #%u",title,input);
            continue;
        }
        ImGui::SetNextItemWidth(-std::min(105.F*ui.dpi,ImGui::GetContentRegionAvail().x*.38F));
        Json value;
        if (key=="asset") {
            const auto& assets=session_.context().assets();
            const auto name=v.get<std::string>();
            const auto found=assets.records().find(name);
            const auto text=found==assets.records().end()?name:found->second.virtualPath;
            if (ImGui::BeginCombo(ui::tr("Image"),text.empty()?ui::tr("Select Texture"):text.c_str())) {
                for (const auto& [id,record]:assets.records()) {
                    if (!assetTypeRegistry().matches(record.path,{"image"}) ||
                        record.virtualPath.find(":/Generated/MaterialGraphs/")!=std::string::npos) continue;
                    if (ImGui::Selectable(record.virtualPath.c_str(),text==record.virtualPath)) value=id;
                    ui.observe("mg.texture."+id);
                }
                ImGui::EndCombo();
            }
        } else if (key=="op") {
            static const char* names[]{"add","subtract","multiply","divide","min","max"};
            if (ImGui::BeginCombo(title,ui::tr(v.get_ref<const std::string&>().c_str()))) {
                for (const auto* name:names)
                    if (ImGui::Selectable(ui::tr(name),v==name)) value=name;
                ImGui::EndCombo();
            }
        } else if (v.is_array() && v.size()==3) {
            auto color=v.get<Value>();
            if (ImGui::ColorEdit3(title,color.data(),ImGuiColorEditFlags_Float)) value=color;
        } else if (v.is_array()) {
            auto pair=v.get<std::array<float,2>>();
            if (ImGui::DragFloat2(title,pair.data(),.01F,-128,128,"%.2f",ImGuiSliderFlags_AlwaysClamp)) value=pair;
        } else {
            float amount=v.get<float>();
            const bool scalar=node.kind=="Math" || node.kind=="Scalar";
            const float low=scalar?-1024.F:key=="power"?.01F:0.F, high=scalar?1024.F:key=="power"?32.F:1.F;
            if (ImGui::DragFloat(title,&amount,.01F,low,high,"%.3f",ImGuiSliderFlags_AlwaysClamp)) value=amount;
        }
        const auto field="mg.field."+key;
        ui.observe(field);
        if (ImGui::IsItemActive()) doc().deferPublishForFrame();
        if (!value.is_null() && value!=v)
            run("mg.patch",{{"node",node.id},{"fields",{{key,value}}},{"revision",doc().revision()}},
                field+std::to_string(node.id));
        if (ImGui::IsItemDeactivatedAfterEdit()) session_.edits().endContinuousEdit();
    }
    ImGui::PopID();
}
}
