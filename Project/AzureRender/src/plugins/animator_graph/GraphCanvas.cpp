#include "GraphPanel.hpp"
#include <algorithm>
#include <cmath>

namespace azurerender::animator_graph {
using Id = ui::NodeGraphId;
using Tone = ui::GraphTone;
namespace {
ui::NodeGraphNode startNode(Id id, const char* name, const char* label, Tone tone) {
    ui::NodeGraphNode result{id,name,label,"",tone};
    result.outputs.push_back({id*2+1,"连出"});
    return result;
}
}

GraphCanvas::GraphCanvas(const Json& graph, const LayerClock* clock) : edges(visibleEdges(graph)) {
    data.nodes.push_back(startNode(0,"Entry","默认入口",Tone::Accent));
    data.nodes.push_back(startNode(1,"Any State","任意状态",Tone::Violet));
    std::map<std::string,Id> ids, groups;
    // Use a total order on contracted blocks, then on members. This always
    // yields a DAG for forward layout, including interleaved sub-state paths.
    std::vector<std::pair<Id,Id>> rank{{0,0},{1,1}};
    for (const auto& state : graph.at("states")) {
        const auto id = static_cast<Id>(data.nodes.size());
        const auto name = state.at("name").get<std::string>();
        ids[name] = id;
        const auto separator = name.rfind('/');
        std::string title = name;
        Id block = id;
        if (separator != std::string::npos && separator && separator+1 < name.size()) {
            const auto parent = name.substr(0,separator);
            title = name.substr(separator+1);
            const auto [it, inserted] = groups.emplace(parent,static_cast<Id>(data.groups.size()));
            if (inserted) data.groups.push_back({id,parent,Tone::Violet,{}});
            auto& group = data.groups.at(it->second);
            group.members.push_back(id);
            block = group.id;
        }
        rank.emplace_back(block,id);
        const bool playing = clock && name == clock->state;
        const bool initial = graph.at("initial") == name;
        if (playing) active = id;
        const auto badge = playing ? (clock->blend < 1 ? std::to_string(std::lround(clock->blend*100))+"%" :
                                      std::string("活跃")) : initial ? "默认" : "";
        data.nodes.push_back({id,title,"Clip "+std::to_string(state.at("clip").get<unsigned>())+
            (state.value("loop",true) ? "   循环" : "   单次"),badge,
            playing ? Tone::Amber : initial ? Tone::Accent : Tone::Neutral,
            {{id*2,"进入"}},{{id*2+1,"过渡"}}});
    }
    const auto connect = [&](Id from, Id to) {
        data.edges.push_back({static_cast<Id>(data.edges.size()),from,to,from*2+1,
                              ui::GraphEdgeStyle::Explicit,rank.at(from) >= rank.at(to),to*2});
    };
    connect(0,ids.at(graph.at("initial").get<std::string>()));
    for (const auto& ref : edges) {
        const auto& edge = graph.at(ref.table).at(ref.index);
        const auto from = anyGroup(edge).empty() ? ids.at(edge.at("from").get<std::string>()) : 1U;
        connect(from,ids.at(edge.at("to").get<std::string>()));
    }
}

void GraphPanel::rigPreview() {
    if (!doc.model() || doc.preview()->live || doc.model()->jointNodes.empty()) return;
    const auto& model = *doc.model();
    const auto& pose = doc.preview()->pose();
    ImGui::SeparatorText("骨骼试播");
    const auto lo = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x, height = 158*ui.dpi;
    ImGui::Dummy({width,height});
    if (!ImGui::IsItemVisible()) return;
    const auto theme = ui::ThemeTokens::dark();
    auto& draw = *ImGui::GetWindowDrawList();
    const ImVec2 hi{lo.x+width,lo.y+height};
    draw.AddRectFilled(lo,hi,ImGui::GetColorU32(theme.recessed),4*ui.dpi);
    draw.PushClipRect(lo,hi,true);
    const float extent = std::max({.1F,model.boundsMax[0]-model.boundsMin[0],
        model.boundsMax[1]-model.boundsMin[1],model.boundsMax[2]-model.boundsMin[2]});
    const float scale = std::min(width,height)*.7F/extent;
    const auto point = [&](std::size_t i) {
        const auto& m = pose.at(i);
        const auto x = m[12]-.5F*(model.boundsMax[0]+model.boundsMin[0]);
        const auto y = m[13]-.5F*(model.boundsMax[1]+model.boundsMin[1]);
        const auto z = m[14]-.5F*(model.boundsMax[2]+model.boundsMin[2]);
        return ImVec2{lo.x+width*.5F+scale*(x+.33F*z),lo.y+height*.5F-scale*(y-.18F*z)};
    };
    for (const auto joint : model.jointNodes) {
        const auto parent = model.nodes.at(joint).parent;
        const auto end = point(joint);
        if (parent >= 0) {
            const auto start = point(static_cast<std::size_t>(parent));
            draw.AddLine(start,end,ImGui::GetColorU32(theme.accent),2*ui.dpi);
            draw.AddCircle(start,4*ui.dpi,ImGui::GetColorU32(theme.accent));
        }
        draw.AddCircleFilled(end,3*ui.dpi,ImGui::GetColorU32(theme.warning));
    }
    draw.PopClipRect();
    const auto& first = pose.at(model.jointNodes.front());
    ImGui::TextDisabled("%zu 关节    %.2f   %.2f   %.2f",model.jointNodes.size(),first[12],first[13],first[14]);
}

void GraphCanvas::draw(const EditorPanelUi& view, ui::NodeGraphCanvasState& state,
                       const ui::NodeGraphEditHooks& hooks, const LayerClock* clock) const {
    state = ui::NodeGraphCanvas::draw("##animator-canvas",data,state,{},hooks);
    view.observe("animator.canvas");
    const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    if (!ImGui::IsItemVisible() || b.y-a.y < 48*view.dpi) return;
    const auto layout = ui::NodeGraphCanvas::layout(data);
    const auto point = [&](ImVec2 p) {
        return ImVec2{(a.x+b.x)*.5F+view.dpi*(state.panX+p.x*state.zoom),
                      (a.y+b.y)*.5F+view.dpi*(state.panY+p.y*state.zoom)};
    };
    auto& draw = *ImGui::GetWindowDrawList();
    draw.PushClipRect(a,b,true);
    if (clock && active != ui::noGraphId) {
        const auto box = layout.nodes.at(active);
        const auto lo = point(box.min), hi = point(box.max);
        const auto color = ImGui::GetColorU32(ui::graphColor(Tone::Amber));
        draw.AddRect({lo.x-3,lo.y-3},{hi.x+3,hi.y+3},color,6*view.dpi,2*view.dpi);
        draw.AddRectFilled({lo.x,hi.y+3},{lo.x+(hi.x-lo.x)*clock->blend,hi.y+6},color,2*view.dpi);
    }
    draw.PopClipRect();
    if (!view.observeRect) return;
    const auto observe = [&](const std::string& key, ImVec2 p) {
        if (p.x > a.x+4 && p.x < b.x-4 && p.y > a.y+4 && p.y < b.y-4)
            view.observeRect("animator."+key,{p.x-3,p.y-3,6,6});
    };
    for (std::size_t i=0; i<layout.nodes.size(); ++i) {
        const auto& r = layout.nodes[i];
        const auto key = std::to_string(i);
        observe("node."+key, point({(r.min.x+r.max.x)*.5F,r.min.y+(r.max.y-r.min.y)*.25F}));
        if (i >= firstState) observe("in."+key,point({r.min.x+8,r.max.y-16}));
        observe("out."+key,point({r.max.x-8,r.max.y-16}));
    }
    for (std::size_t i=0; i<layout.edges.size(); ++i)
        observe("wire."+std::to_string(i),point(layout.edges[i].at(.5F)));
}
}
