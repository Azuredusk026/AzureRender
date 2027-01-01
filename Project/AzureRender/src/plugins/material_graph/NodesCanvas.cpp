#include "GraphPanel.hpp"
#include "runtime/AssetTypeRegistry.hpp"
#include "ui/UiScopes.hpp"
#include "ui/localization/Localization.hpp"
#include <algorithm>

namespace azurerender::material_graph {
// Node IDs and serialized field names are independent from their display text.
const char* nodeTitle(const std::string& kind) {
    if (kind=="Constant") return caption("Constant Color","固定顏色");
    if (kind=="Scalar") return caption("Scalar","純量");
    if (kind=="Texture") return caption("Texture","貼圖");
    if (kind=="UVScale") return caption("UV Scale","UV 縮放");
    if (kind=="UVScroll") return caption("UV Scroll","UV 捲動");
    if (kind=="Mix") return caption("Mix","混合");
    if (kind=="Fresnel") return caption("Fresnel","菲涅耳");
    if (kind=="Math") return caption("Math","數學運算");
    if (kind=="PBR") return caption("Physically Based","物理材質");
    if (kind=="StylizedToon") return caption("Stylized Toon","卡通材質");
    return ui::tr(kind.c_str());
}

const char* nodeHint(const std::string& kind) {
    if (kind=="Constant") return caption("Set a constant RGB color.","設定固定的 RGB 顏色。");
    if (kind=="Scalar") return caption("Set a single numeric value.","設定單一數值。");
    if (kind=="Texture") return caption("Sample an image from the project.","取樣專案中的影像。");
    if (kind=="UVScale") return caption("Scale and offset texture coordinates.","縮放與偏移貼圖座標。");
    if (kind=="UVScroll") return caption("Animate texture coordinates over time.","隨時間捲動貼圖座標。");
    if (kind=="Mix") return caption("Blend two colors by a numeric weight.","依權重混合兩個顏色。");
    if (kind=="Fresnel") return caption("Compute a mask from the viewing angle.","根據視角計算遮罩。");
    if (kind=="Math") return caption("Combine two numbers with a math operation.","對兩個數值進行數學運算。");
    if (kind=="PBR") return caption("Shade the surface using roughness and metallic values.","使用粗糙度與金屬度為表面著色。");
    if (kind=="StylizedToon") return caption("Shade the surface with a stylized shadow edge.","使用風格化的陰影分界為表面著色。");
    return nodeTitle(kind);
}

namespace {
const char* fieldTitle(const std::string& field) {
    if (field=="a") return caption("Input A","輸入 A");
    if (field=="b") return caption("Input B","輸入 B");
    if (field=="t") return caption("Blend","混合權重");
    if (field=="asset") return caption("Image","影像");
    if (field=="op") return caption("Operation","運算");
    if (field=="color") return caption("Color","顏色");
    if (field=="value") return ui::tr("Value");
    if (field=="uv") return "UV";
    if (field=="scale") return caption("Scale","縮放");
    if (field=="offset") return caption("Offset","偏移");
    if (field=="speed") return caption("Speed","速度");
    if (field=="power") return caption("Power","指數");
    if (field=="bias") return caption("Bias","偏移量");
    if (field=="baseColor") return caption("Base Color","基礎顏色");
    if (field=="roughness") return caption("Roughness","粗糙度");
    if (field=="metallic") return caption("Metallic","金屬度");
    if (field=="shadowBorder") return caption("Shadow Edge","陰影分界");
    if (field=="shadowBlur") return caption("Softness","柔化寬度");
    if (field=="shadowColor") return caption("Shadow Color","陰影顏色");
    return ui::tr(field.c_str());
}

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
        ui::NodeGraphNode node{n.id,nodeTitle(type.name),ui::tr(label(out)),"#"+std::to_string(n.id),tone};
        if (n.kind=="Constant") {
            const auto rgb = n.fields.at("color").get<Value>();
            node.tint = {rgb[0],rgb[1],rgb[2],1};
        }
        if (const auto p=positions.find(std::to_string(n.id));p!=positions.end())
            node.position=ImVec2{p->at(0).get<float>(),p->at(1).get<float>()};
        if (out!=Type::Surface) node.outputs.push_back({n.id*4,ui::tr(label(out)),portType(out)});
        for (const auto& pin:type.inputs)
            node.inputs.push_back({n.id*4+Id(node.inputs.size()+1),
                std::string(fieldTitle(pin.name))+"  "+ui::tr(label(pin.type)),portType(pin.type)});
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
    hooks.emptyHint=caption("Right-click to create a node.","按右鍵建立節點。");
    hooks.drawBackgroundContext=[&](ImVec2 graphPos) {
        if (ImGui::IsWindowAppearing()) nodeFilter_.clear();
        std::vector<ui::NodeCreateEntry> entries;
        for (const auto& type:types()) {
            if (type.output==Type::Surface) continue;
            entries.push_back({type.name,nodeTitle(type.name),ui::tr(label(type.output))});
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
        hint(caption("Copy the node and its properties.","複製此節點及其屬性。"));
        std::vector<Id> edges;
        for (const auto& edge:data.edges) if (edge.from==id || edge.to==id) edges.push_back(edge.id);
        if (ImGui::MenuItem(caption("Disconnect All","中斷全部連線"),nullptr,false,!edges.empty())) hooks.disconnectMany(edges);
        ui.observe("mg.context.disconnect");
        hint(edges.empty() ? caption("This node has no connections.","此節點沒有連線。") :
                             caption("Remove every connection on this node.","移除此節點的全部連線。"));
        if (ImGui::MenuItem(ui::tr("Delete"),"Del")) hooks.removeNodes({id});
        ui.observe("mg.context.delete");
        hint(caption("Delete this node and its connections.","刪除此節點及相關連線。"));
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
    const float canvasHeight=wide ? 0.F : std::clamp(ImGui::GetContentRegionAvail().y*.56F,96*ui.dpi,280*ui.dpi);
    canvas_=ui::NodeGraphCanvas::draw("##material-graph",data,canvas_,{0,canvasHeight},hooks);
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
        ImGui::TextWrapped("%s",caption("Select a node to edit it. Drag between ports to connect. Alt-click to disconnect.",
                                       "選取節點以編輯屬性。拖曳連接埠建立連線，按住 Alt 點擊以中斷連線。"));
        return;
    }
    const Node node = *it;
    ImGui::Text("%s  #%u",nodeTitle(node.kind),node.id);
    hint(nodeHint(node.kind));
    if (node.type().output==Type::Surface) {
        const bool toon=node.kind=="StylizedToon";
        const char* title=toon ? caption("Switch to Physically Based","切換至物理材質") : caption("Switch to Stylized Toon","切換至卡通材質");
        if (ui::button(title,{ui::ButtonVariant::Default,false,false,nodeHint(toon?"PBR":"StylizedToon")})) {
            if (run("mg.output",{{"kind",toon?"PBR":"StylizedToon"}})) canvas_.focus=ui::GraphFocus::FitAll;
            return;
        }
        ui.observe("mg.output");
    }
    ui::ScopedId nodeScope(static_cast<int>(node.id));
    if (!ImGui::BeginTable("##properties",2,ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings |
                                           ImGuiTableFlags_NoPadOuterX)) return;
    ImGui::TableSetupColumn("##label",ImGuiTableColumnFlags_WidthStretch,.34F);
    ImGui::TableSetupColumn("##value",ImGuiTableColumnFlags_WidthStretch,.66F);
    for (const auto& [key,v]:node.fields.items()) {
        // A continuous patch can replace the current snapshot mid-draw.
        const auto input=doc().graph()->input(node.id,key);
        const auto field="mg.field."+key;
        ui::ScopedId fieldScope(key.c_str());
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::AlignTextToFramePadding();
        ImGui::TextWrapped("%s",fieldTitle(key));
        ui.observe(field+".label");
        ImGui::TableSetColumnIndex(1);
        if (input) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled(caption("From node #%u","來自節點 #%u"),input);
            hint(caption("Disconnect the input to edit the value here.","中斷輸入連線後，即可編輯此值。"));
            continue;
        }
        ImGui::SetNextItemWidth(-1);
        Json value;
        if (key=="asset") {
            const auto& assets=session_.context().assets();
            const auto name=v.get<std::string>();
            const auto found=assets.records().find(name);
            const auto text=found==assets.records().end()?name:found->second.virtualPath;
            const char* prompt=caption("Select Texture…","選取貼圖…");
            if (ImGui::BeginCombo("##image",text.empty()?prompt:text.c_str())) {
                for (const auto& [id,record]:assets.records()) {
                    if (!assetTypeRegistry().matches(record.path,{"image"}) ||
                        record.virtualPath.find(":/Generated/MaterialGraphs/")!=std::string::npos) continue;
                    if (ImGui::Selectable(record.virtualPath.c_str(),text==record.virtualPath)) value=id;
                    ui.observe("mg.texture."+id);
                    hint(record.virtualPath.c_str());
                }
                ImGui::EndCombo();
            }
            hint(text.empty()?prompt:text.c_str());
        } else if (key=="op") {
            static const char* names[]{"add","subtract","multiply","divide","min","max"};
            const char* titles[]{caption("Add","相加"),caption("Subtract","相減"),caption("Multiply","相乘"),
                                 caption("Divide","相除"),caption("Minimum","最小值"),caption("Maximum","最大值")};
            int operation=static_cast<int>(std::find(std::begin(names),std::end(names),v.get_ref<const std::string&>())-std::begin(names));
            if (ImGui::Combo("##operation",&operation,titles,IM_ARRAYSIZE(titles))) value=names[operation];
        } else if (v.is_array() && v.size()==3) {
            auto color=v.get<Value>();
            if (ImGui::ColorEdit3("##color",color.data(),ImGuiColorEditFlags_Float | ImGuiColorEditFlags_NoLabel)) value=color;
        } else if (v.is_array()) {
            auto pair=v.get<std::array<float,2>>();
            if (ImGui::DragFloat2("##pair",pair.data(),.01F,-128,128,"%.2f",ImGuiSliderFlags_AlwaysClamp)) value=pair;
        } else {
            float amount=v.get<float>();
            const bool scalar=node.kind=="Math" || node.kind=="Scalar";
            const float low=scalar?-1024.F:key=="power"?.01F:0.F, high=scalar?1024.F:key=="power"?32.F:1.F;
            if (ImGui::DragFloat("##amount",&amount,.01F,low,high,"%.3f",ImGuiSliderFlags_AlwaysClamp)) value=amount;
        }
        ui.observe(field);
        if (ImGui::IsItemActive()) doc().deferPublishForFrame();
        if (!value.is_null() && value!=v)
            run("mg.patch",{{"node",node.id},{"fields",{{key,value}}},{"revision",doc().revision()}},
                field+std::to_string(node.id));
        if (ImGui::IsItemDeactivatedAfterEdit()) session_.edits().endContinuousEdit();
    }
    ImGui::EndTable();
}
}
