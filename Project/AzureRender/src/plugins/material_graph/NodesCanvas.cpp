#include "GraphPanel.hpp"
#include "runtime/AssetTypeRegistry.hpp"
#include <algorithm>

namespace azurerender::material_graph {
namespace {
using Tone = ui::GraphTone;
ui::NodeGraphViewData diagramFor(const Graph& graph) {
    ui::NodeGraphViewData data;
    for (const auto& n:graph.nodes) {
        const auto& type = n.type();
        const auto out = type.output;
        const auto tone = out==Type::Surface ? Tone::Amber : out==Type::UV ? Tone::Violet :
                          out==Type::Number ? Tone::Neutral : Tone::Accent;
        ui::NodeGraphNode node{n.id,n.kind,label(out),"#"+std::to_string(n.id),tone};
        if (n.kind=="Constant") {
            const auto rgb = n.fields.at("color").get<Value>();
            node.tint = {rgb[0],rgb[1],rgb[2],1};
        }
        if (out!=Type::Surface) node.outputs.push_back({n.id*4,label(out)});
        for (const auto& pin:type.inputs)
            node.inputs.push_back({n.id*4+Id(node.inputs.size()+1),pin.name+"  "+label(pin.type)});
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
    if (!doc().graph()) {
        ImGui::TextWrapped("新建图材质，或填写已有图材质的挂载路径后打开。");
        return;
    }
    const auto& graph = *doc().graph();
    const auto data = diagramFor(graph);
    Json proposed;
    auto remove=ui::noGraphId;
    ui::NodeGraphEditHooks hooks;
    hooks.connect=[&](Id from,Id,Id to,Id port) {
        proposed = {{"from",from},{"to",to},{"pin",graph.node(to).type().inputs.at(port-to*4-1).name},
                    {"revision",doc().revision()}};
    };
    hooks.disconnect=[&](Id edge){remove=edge;};
    canvas_=ui::NodeGraphCanvas::draw("##material-graph",data,canvas_,{0,wide?0:280*ui.dpi},hooks);
    ui.observe("mg.canvas");
    const auto lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
    if (ImGui::IsItemVisible() && ui.observeRect) {
        const auto layout=ui::NodeGraphCanvas::layout(data);
        const auto mark = [&](const std::string& name,ImVec2 p) {
            const float x = (lo.x+hi.x)*.5F+ui.dpi*(canvas_.panX+p.x*canvas_.zoom);
            const float y = (lo.y+hi.y)*.5F+ui.dpi*(canvas_.panY+p.y*canvas_.zoom);
            if (x>lo.x+2 && x<hi.x-2 && y>lo.y+2 && y<hi.y-2)
                ui.observeRect("mg."+name,{x-3,y-3,6,6});
        };
        for (std::size_t i=0;i<layout.nodes.size();++i) {
            const auto& r=layout.nodes[i];
            const auto& n=graph.nodes[i];
            const auto id=std::to_string(n.id);
            mark("node."+id,{(r.min.x+r.max.x)*.5F,r.min.y+20});
            if (!data.nodes[i].outputs.empty()) mark("out."+id,{r.max.x-3,r.min.y+62.5F});
            const auto& inputs=n.type().inputs;
            for (std::size_t k=0;k<inputs.size();++k)
                mark("in."+id+"."+inputs[k].name,{r.min.x+3,r.min.y+62.5F+21*float(k)});
        }
        for (std::size_t i=0;i<layout.edges.size();++i)
            mark("wire."+std::to_string(i),layout.edges[i].at(.5F));
    }
    if (!proposed.is_null()) {
        if (run("mg.connect",std::move(proposed))) canvas_.focus=ui::GraphFocus::FitAll;
    } else if (remove!=ui::noGraphId) disconnect(graph,remove);
}

void GraphPanel::properties(const EditorPanelUi& ui) {
    if (!doc().graph()) return;
    const auto& graph = *doc().graph();
    const auto it=std::find_if(graph.nodes.begin(),graph.nodes.end(),[&](const auto& n) {
        return n.id==canvas_.selectedNode;
    });
    if (it==graph.nodes.end()) {
        ImGui::TextWrapped("点击节点编辑参数。拖动输出到输入连线，按住 Alt 点击连线断开。");
        return;
    }
    const Node node = *it;
    ImGui::Text("%s  #%u",node.kind.c_str(),node.id);
    if (node.type().output==Type::Surface) {
        const bool toon=node.kind=="StylizedToon";
        if (ui::button(toon?"切换为 PBR":"切换为 StylizedToon")) {
            if (run("mg.output",{{"kind",toon?"PBR":"StylizedToon"}})) canvas_.focus=ui::GraphFocus::FitAll;
            return;
        }
        ui.observe("mg.output");
    }
    ImGui::PushID(int(node.id));
    for (const auto& [key,v]:node.fields.items()) {
        // A continuous patch can replace the current snapshot mid-draw.
        const auto input=doc().graph()->input(node.id,key);
        if (input) {
            ImGui::TextDisabled("%s  <-  #%u",key.c_str(),input);
            continue;
        }
        ImGui::SetNextItemWidth(-std::min(105.F*ui.dpi,ImGui::GetContentRegionAvail().x*.38F));
        const char* title=key.c_str();
        Json value;
        if (key=="asset") {
            const auto& assets=session_.context().assets();
            const auto name=v.get<std::string>();
            const auto found=assets.records().find(name);
            const auto text=found==assets.records().end()?name:found->second.virtualPath;
            if (ImGui::BeginCombo("图像",text.empty()?"选择纹理":text.c_str())) {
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
            if (ImGui::BeginCombo(title,v.get_ref<const std::string&>().c_str())) {
                for (const auto* name:names)
                    if (ImGui::Selectable(name,v==name)) value=name;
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
        if (!value.is_null() && value!=v)
            run("mg.patch",{{"node",node.id},{"fields",{{key,value}}},{"revision",doc().revision()}},
                field+std::to_string(node.id));
        if (ImGui::IsItemDeactivatedAfterEdit()) session_.edits().endContinuousEdit();
    }
    ImGui::PopID();
}
}
