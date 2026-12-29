#include "plugins/narrative/panels/StoryGraphView.hpp"

#include "narrative/NarrativeCommandRegistry.hpp"
#include "StoryCommandWidgets.hpp"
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
    if (input>available.size()) return {};
    Json request{{"node",source.at("id")},{"next",target.at("id")},{"input",available[input-1].id}};
    if (const auto* schema=command(source,catalog_)) {
        if (output<firstCommandPort || output-firstCommandPort>=schema->outputs.size()) return {};
        request["output"]=schema->outputs.at(output-firstCommandPort).id;
    } else if (output>=firstChoicePort && source.contains("choices") &&
               output-firstChoicePort<source.at("choices").size()) {
        request["choice"]=output-firstChoicePort;
    } else if (output!=1) return {};
    return request;
}

GraphView::GraphView(const Json& document, Catalog catalog) : catalog_(std::move(catalog)) {
    if (!document.contains("nodes") || !document.contains("chapters")) return;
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
    search.clear();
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
    review.search=search;
    hits=matches(doc,search);
    if (!hits.empty()) {
        const auto exact=find(search);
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

const ui::NodeGraphViewData& GraphView::page(const Json& document, Id selected) {
    const auto where=sections_.find(selected);
    const auto first=where==sections_.end() ? 0 : where->second.rank/pageSize*pageSize;
    if (first==pages_[active_].first && !pages_[active_].graph.nodes.empty())
        return pages_[active_].graph;
    active_=1-active_;
    auto& page=pages_[active_];
    if (first==page.first && !page.graph.nodes.empty()) return page.graph;
    page={};
    page.first=first;
    const auto last=std::min(first+pageSize,order_.size());
    std::uint32_t edgeId=0;
    for (auto i=first; i<last; ++i) {
        const auto id=order_[i];
        const auto& node=document.at("nodes").at(id-1);
        ui::NodeGraphNode card;
        card.id=id;
        card.title=node.at("id");
        card.type=section(id);
        card.badge=graphSpeaker(document,node);
        card.tone=node.contains("choices") ? ui::GraphTone::Amber : ui::GraphTone::Accent;
        if (node.value("ending",false)) { card.badge="END"; card.tone=ui::GraphTone::Violet; }
        const auto* schema=command(node,catalog_);
        if (schema) {
            card.title=schema->title;
            card.type=schema->category;
            card.badge=node.at("id");
            card.tint=commandTint(schema->rgb);
        }
        Id inputIndex=1;
        for (const auto& input : inputs(node)) card.inputs.push_back({inputIndex++,input.label});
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
                if (rank>=first && rank<last)
                    page.graph.edges.push_back({++edgeId,id,dest,port,ui::GraphEdgeStyle::Explicit,rank<=i,
                                                inputId(document.at("nodes").at(dest-1),route,catalog_)});
                else label=target+"  /  "+label;
            }
            card.outputs.push_back({port,std::move(label)});
        };
        if (schema) {
            Id port=firstCommandPort;
            const auto& routes=node.at("command").at("routes");
            for (const auto& output : schema->outputs)
                add(routes.at(output.id),port++,output.label);
        } else if (!node.value("ending",false))
            add(node,node.contains("link") ? 2 : 1,node.contains("link") ? "activity" : node.contains("next") ? "next" : "+ next");
        if (node.contains("choices")) {
            Id port=firstChoicePort;
            for (const auto& choice : node.at("choices")) {
                auto label=choice.at("text").get<std::string>();
                if (choice.contains("when")) label+="  if "+choice.at("when").dump();
                if (choice.contains("set")) label+="  set "+choice.at("set").dump();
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
