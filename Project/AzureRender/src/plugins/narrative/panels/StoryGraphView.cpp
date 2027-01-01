#include "plugins/narrative/panels/StoryGraphView.hpp"

#include "narrative/NarrativeCommandRegistry.hpp"
#include "StoryCommandWidgets.hpp"
#include "StoryLabels.hpp"
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace azurerender::story {
using Json=nlohmann::json;

void frameTallNode(const ui::NodeGraphViewData& graph, ui::NodeGraphCanvasState& state, float logicalHeight) {
    if (state.focus!=ui::GraphFocus::Selected || logicalHeight<=0) return;
    const auto node=std::find_if(graph.nodes.begin(),graph.nodes.end(),
                                 [&](const auto& row){return row.id==state.selectedNode;});
    if (node==graph.nodes.end() || node->outputs.size()<5) return;
    const auto bounds=ui::NodeGraphCanvas::layout(graph).nodes.at(node-graph.nodes.begin());
    if (bounds.max.y-bounds.min.y <= logicalHeight) return;
    state.focus=ui::GraphFocus::None;
    state.zoom=1.F;
    state.panX=-.5F*(bounds.min.x+bounds.max.x);
    state.panY=-bounds.min.y-.5F*logicalHeight+12.F;
}

std::string graphSpeaker(const Json& document, const Json& node) {
    if (node.contains("command")) return node.at("command").at("type");
    if (node.contains("speaker")) return node.at("speaker").get<std::string>();
    if (node.contains("speakerActor") && document.contains("cast") && document.at("cast").contains(node.at("speakerActor")))
        return document.at("cast").at(node.at("speakerActor")).value("name",node.at("speakerActor").get<std::string>());
    return {};
}

namespace {
std::string expressionSummary(const Json& terms,const char* scalar) {
    std::string result;
    for (const auto& [name,term] : terms.items()) {
        if (!result.empty()) result+=", ";
        const auto& value=term.is_object() ? term.at("value") : term;
        const auto op=term.is_object() ? term.at("op").get<std::string>() : std::string(scalar);
        result+=name+" "+op+" ";
        if (value.is_boolean()) result+=value.get<bool>() ? label("True","真") : label("False","假");
        else if (value.is_string()) result+=value.get_ref<const std::string&>();
        else result+=value.dump();
    }
    return result;
}

constexpr ui::NodeGraphId firstCommandPort=2000;
constexpr ui::NodeGraphId firstChoicePort=100;
const narrative::CommandSchema* command(const Json& node, const GraphView::Catalog& catalog) {
    if (!node.contains("command")) return nullptr;
    if (!catalog) throw std::logic_error("A command card requires a schema");
    return &catalog->at(node.at("command").at("type"));
}

ui::NodeGraphId inputId(const Json& destination, const Json& edge, const GraphView::Catalog& catalog) {
    const auto* target=command(destination,catalog);
    if (!target || !edge.contains("input")) return 1;
    const auto& port=target->input(edge.at("input"));
    return 1+static_cast<ui::NodeGraphId>(&port-target->inputs.data());
}
} // namespace

const std::vector<narrative::Port>& GraphView::inputs(const Json& node) const {
    static const std::vector<narrative::Port> dialogue{{"in","target"}};
    const auto* schema=command(node,catalog_);
    return schema ? schema->inputs : dialogue;
}

GraphView::Address GraphView::inputAt(std::size_t position) const {
    if (position >= inputCount()) throw std::out_of_range("Unknown graph input");
    const auto end=std::upper_bound(inputOffsets_.begin(),inputOffsets_.end(),position);
    const auto row=static_cast<std::size_t>(end-inputOffsets_.begin()-1);
    return {order_[row],position-inputOffsets_[row]};
}

std::size_t GraphView::firstInput(Id id) const {
    return inputOffsets_.at(sections_.at(id).rank);
}

Json GraphView::connect(const Json& nodes, Id from, Id output, Id to, Id input) const {
    if (!from || !to || !input || from>nodes.size() || to>nodes.size()) return {};
    const auto& source=nodes.at(from-1);
    const auto& target=nodes.at(to-1);
    const auto& available=inputs(target);
    Json request{{"node",source.at("id")},{"next",target.at("id")}};
    if (input>available.size()) {
        const auto it=activities_.find(target.at("id"));
        const auto index=input-available.size()-1;
        if (it==activities_.end() || index>=it->second.size()) return {};
        request["link"]=it->second[index];
        request["input"]=available.front().id;
    } else request["input"]=available[input-1].id;
    if (output>=1000 && output-1000<hotspots_.size()) {
        request["hotspot"]=hotspots_.at(output-1000);
    } else if (const auto* schema=command(source,catalog_)) {
        if (output<firstCommandPort || output-firstCommandPort>=schema->outputs.size()) return {};
        request["output"]=schema->outputs.at(output-firstCommandPort).id;
    } else if (output>=firstChoicePort && source.contains("choices") &&
               output-firstChoicePort<source.at("choices").size()) {
        request["choice"]=output-firstChoicePort;
    } else if ((!standalone_ && source.value("ending",false)) || output!=(source.contains("link") ? 2u : 1u)) return {};
    return request;
}

std::string GraphView::destination(const Json& edge) const {
    if (edge.contains("link")) return resumes_.at(edge.at("link"));
    return edge.value("next","");
}

GraphView::Id GraphView::targetPort(const Json& target, const Json& edge) const {
    if (!edge.contains("link")) return inputId(target,edge,catalog_);
    const auto& links=activities_.at(target.at("id"));
    const auto it=std::find(links.begin(),links.end(),edge.at("link").get<std::string>());
    return static_cast<Id>(inputs(target).size()+(it-links.begin())+1);
}

GraphView::Json GraphView::incident(const Json& document, Id node, Id port, bool output) const {
    const auto& nodes=document.at("nodes");
    const auto& selected=nodes.at(node-1);
    auto result=Json::array();
    const bool all=port==ui::noGraphId;
    const auto visit=[&](Id from,Id pin,const Json& edge,bool hotspot=false) {
        if (!all && output && (from!=node || port!=pin)) return;
        const auto dest=find(hotspot ? edge.value("node","") : destination(edge));
        if (dest==ui::noGraphId) return;
        if (all) {
            if (dest!=node && (from!=node || (hotspot && !edge.contains("source")))) return;
        } else if (!output && (dest!=node || targetPort(selected,edge)!=port)) return;
        auto request=connect(nodes,from,pin,dest,1);
        if (request.empty()) return;
        request.erase("next");
        request.erase("input");
        result.push_back(std::move(request));
    };
    for (auto id : order_) {
        if (!all && output && id!=node) continue;
        const auto& row=nodes.at(id-1);
        if (const auto* schema=command(row,catalog_)) {
            Id pin=firstCommandPort;
            for (const auto& item : schema->outputs) visit(id,pin++,row.at("command").at("routes").at(item.id));
        } else visit(id,row.contains("link") ? 2 : 1,row);
        Id pin=firstChoicePort;
        if (row.contains("choices")) for (const auto& choice : row.at("choices")) visit(id,pin++,choice);
    }
    // A global hotspot can appear on several cards, but owns exactly one route.
    Id pin=1000;
    if (document.contains("hotspots")) for (const auto& area : document.at("hotspots"))
        visit(area.contains("source") ? find(area.at("source")) : node,pin++,area,true);
    return result;
}

GraphView::GraphView(const Json& document, Catalog catalog, Json positions, bool standalone)
    : catalog_(std::move(catalog)), positions_(std::move(positions)), standalone_(standalone) {
    if (!document.contains("nodes") || !document.contains("chapters")) return;
    if (document.contains("hotspots")) for (const auto& area : document.at("hotspots"))
        hotspots_.push_back(area.at("id"));
    if (document.contains("links")) for (const auto& [id,link] : document.at("links").items()) {
        resumes_.emplace(id,link.at("resume"));
        activities_[link.at("resume")].push_back(id);
    }
    const auto& nodes=document.at("nodes");
    for (std::size_t i=0; i<nodes.size(); ++i) ids_.emplace(nodes[i].at("id"),static_cast<Id>(i+1));
    for (const auto& chapter : document.at("chapters")) {
        for (const auto& scene : chapter.at("scenes")) {
            for (const auto& name : scene.at("nodes")) {
                const auto id=find(name);
                sections_.emplace(id,Section{chapter.at("title"),scene.at("title"),order_.size()});
                if (id==ui::noGraphId) throw std::logic_error("Unknown node in scene outline");
                order_.push_back(id);
                inputOffsets_.push_back(inputOffsets_.back()+inputs(nodes.at(id-1)).size());
            }
        }
    }
}

GraphView::Id GraphView::find(const std::string& name) const {
    const auto found=ids_.find(name);
    return found==ids_.end() ? ui::noGraphId : found->second;
}

std::string GraphView::section(Id id) const {
    const auto it=sections_.find(id);
    return it==sections_.end() ? std::string{} : it->second.chapter+" / "+it->second.scene;
}

void GraphView::openReview(const std::string& current) {
    review={};
    issue=-1;
    trail_.clear();
    search.Clear();
    hits.clear();
    if (order_.empty()) return;
    const Id selected=find(current);
    visit(selected==ui::noGraphId ? order_.front() : selected,false);
}

void GraphView::visit(Id id, bool remember) {
    if (!sections_.count(id)) return;
    if (remember && id!=review.selectedNode && sections_.count(review.selectedNode)) {
        if (trail_.size()==64) trail_.erase(trail_.begin());
        trail_.push_back(review.selectedNode);
    }
    review.selectedNode=id;
    review.selectedEdge=review.selectedResource=ui::noGraphId;
    review.focus=ui::GraphFocus::Selected;
    issue=-1;
}

bool GraphView::back() {
    if (trail_.empty()) return false;
    visit(trail_.back(),false);
    trail_.pop_back();
    return true;
}

const std::vector<GraphView::Route>& GraphView::routes(Id id) const {
    static const std::vector<Route> none;
    const auto& routes=pages_[active_].routes;
    const auto it=routes.find(id);
    return it==routes.end() ? none : it->second;
}

std::vector<GraphView::Id> GraphView::matches(const Json& doc, const std::string& query) const {
    std::vector<Id> result;
    if (query.empty()) return result;
    const auto includes=[&](const Json& row, const char* field) {
        return row.contains(field) && row.at(field).get_ref<const std::string&>().find(query)!=std::string::npos;
    };
    const auto& nodes=doc.at("nodes");
    for (auto id : order_) {
        const auto& node=nodes.at(id-1);
        if (includes(node,"id") || includes(node,"text") ||
            graphSpeaker(doc,node).find(query)!=std::string::npos ||
            (node.contains("choices") && std::any_of(node.at("choices").begin(),node.at("choices").end(),
                 [&](const auto& item) { return includes(item,"text"); })))
            result.push_back(id);
    }
    return result;
}

void GraphView::searchReview(const Json& doc) {
    const bool remember=review.search.empty();
    review.search=search.InputBuf;
    hits=matches(doc,review.search);
    if (!hits.empty()) {
        const auto exact=find(review.search);
        visit(exact==ui::noGraphId ? hits.front() : exact,remember);
    }
}

std::size_t GraphView::hitIndex() const {
    return static_cast<std::size_t>(std::find(hits.begin(),hits.end(),review.selectedNode)-hits.begin());
}

void GraphView::stepMatch(int direction) {
    if (hits.empty()) return;
    const auto i=hitIndex(), count=hits.size();
    if (direction<0) visit(hits[i==0 ? count-1 : i-1]);
    else visit(hits[i+1>=count ? 0 : i+1]);
}

void GraphView::setReport(Json result) {
    report_=std::move(result);
    issue=-1;
    filter=0;
    tones_.clear();
    pages_={};
    for (const auto& row : report_.at("issues")) {
        const auto id=find(row.at("node"));
        if (id==ui::noGraphId) continue;
        if (row.at("severity")=="error") tones_[id]=ui::GraphTone::Rose;
        else if (row.at("severity")=="warning") tones_.emplace(id,ui::GraphTone::Amber);
    }
}

const ui::NodeGraphViewData& GraphView::page(const Json& document, Id selected, Id pinned) {
    const auto where=sections_.find(selected);
    const auto first=where==sections_.end() ? 0 : where->second.rank/pageSize*pageSize;
    const auto last=std::min(first+pageSize,order_.size());
    const auto pin=sections_.find(pinned);
    if (pin==sections_.end() || (pin->second.rank>=first && pin->second.rank<last)) pinned=ui::noGraphId;
    if (first==pages_[active_].first && pinned==pages_[active_].pinned && !pages_[active_].graph.nodes.empty())
        return pages_[active_].graph;
    active_=1-active_;
    auto& page=pages_[active_];
    if (first==page.first && pinned==page.pinned && !page.graph.nodes.empty()) return page.graph;
    page={};
    page.first=first;
    page.pinned=pinned;
    std::vector<std::size_t> visible;
    if (pinned!=ui::noGraphId && pin->second.rank<first) visible.push_back(pin->second.rank);
    for (auto i=first; i<last; ++i) visible.push_back(i);
    if (pinned!=ui::noGraphId && pin->second.rank>=last) visible.push_back(pin->second.rank);
    std::uint32_t edgeId=0;
    for (const auto i : visible) {
        const auto id=order_[i];
        const auto& node=document.at("nodes").at(id-1);
        ui::NodeGraphNode card;
        card.id=id;
        card.title=node.at("id");
        if (positions_.contains(card.title)) {
            const auto& point=positions_.at(card.title);
            card.position=ImVec2(point.at(0).get<float>(),point.at(1).get<float>());
        }
        card.type=section(id);
        card.badge=graphSpeaker(document,node);
        if (standalone_ && !node.contains("command")) {
            const auto& line=node.at("text").get_ref<const std::string&>();
            auto count=std::min<std::size_t>(96,line.find_first_of("\r\n"));
            while (count && count<line.size() && (line[count]&0xc0)==0x80) --count;
            if (count && !line.empty()) card.type=line.substr(0,count);
        }
        card.tone=node.contains("choices") ? ui::GraphTone::Amber : ui::GraphTone::Accent;
        if (node.value("ending",false)) { card.badge=label("End","結束"); card.tone=ui::GraphTone::Violet; }
        const auto* schema=command(node,catalog_);
        if (schema) {
            card.title=standalone_ ? label("Wait","等待") : schema->title;
            card.type=standalone_ ? label("Timing","時間") : schema->category;
            card.badge=node.at("id");
            card.tint=commandTint(schema->rgb);
        }
        if (document.contains("start") && document.at("start")==node.at("id"))
            card.badge=label("Entry","起點");
        Id inputIndex=1;
        for (const auto& input : inputs(node))
            card.inputs.push_back({inputIndex++, !schema || standalone_ ? label("In","輸入") : input.label,ui::GraphPortKind::Flow});
        if (const auto it=activities_.find(node.at("id")); it!=activities_.end())
            for (const auto& activity : it->second)
                card.inputs.push_back({inputIndex++,label("Activity / ","活動 / ")+activity,ui::GraphPortKind::Flow});
        if (tones_.count(id)) { card.tone=tones_.at(id); card.tint={}; }
        const auto add=[&](const Json& route, Id port, std::string label, const char* key="next") {
            auto target=route.value(key,"");
            if (route.contains("link")) {
                const auto name=route.at("link").get<std::string>();
                target=document.at("links").at(name).at("resume");
                label+="  /  "+name;
            }
            const auto dest=find(target);
            if (dest!=ui::noGraphId) {
                page.routes[id].push_back({port,dest,label});
                const auto rank=sections_.at(dest).rank;
                if ((rank>=first && rank<last) || dest==pinned) {
                    const auto& destination=document.at("nodes").at(dest-1);
                    const auto input=targetPort(destination,route);
                    page.graph.edges.push_back({++edgeId,id,dest,port,ui::GraphEdgeStyle::Explicit,rank<=i,input});
                } else label=target+"  /  "+label;
            }
            card.outputs.push_back({port,std::move(label),ui::GraphPortKind::Flow});
        };
        if (schema) {
            Id port=firstCommandPort;
            const auto& routes=node.at("command").at("routes");
            for (const auto& output : schema->outputs)
                add(routes.at(output.id),port++,standalone_ ? label("Done","完成") : output.label);
        } else if (standalone_ || !node.value("ending",false))
            add(node,node.contains("link") ? 2 : 1,node.contains("link") ? label("Activity","活動") :
                node.contains("next") ? label("Next","下一句") : label("+ Next","+ 下一句"));
        if (node.contains("choices")) {
            Id port=firstChoicePort;
            for (const auto& choice : node.at("choices")) {
                auto label=choice.at("text").get<std::string>();
                if (choice.contains("when") && !choice.at("when").empty())
                    label+=story::label("  if ","  條件 ")+expressionSummary(choice.at("when"),"==");
                if (choice.contains("set") && !choice.at("set").empty())
                    label+=story::label("  set ","  設定 ")+expressionSummary(choice.at("set"),"=");
                add(choice,port++,std::move(label));
            }
        }
        if (document.contains("hotspots")) {
            Id port=1000;
            for (const auto& area : document.at("hotspots")) {
                if (!area.contains("source") || area.at("source")==node.at("id"))
                    add(area,port,"@ "+area.value("label",area.at("id").get<std::string>()),"node");
                ++port;
            }
        }
        page.graph.nodes.push_back(std::move(card));
    }
    return page.graph;
}
} // namespace azurerender::story
