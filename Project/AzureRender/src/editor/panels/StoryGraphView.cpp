#include "editor/panels/StoryGraphView.hpp"

#include <algorithm>
#include <utility>

namespace azurerender::story {
using Json=nlohmann::json;

std::string graphSpeaker(const Json& document, const Json& node) {
    if (node.contains("speaker")) return node.at("speaker").get<std::string>();
    if (node.contains("speakerActor") && document.contains("cast") && document.at("cast").contains(node.at("speakerActor")))
        return document.at("cast").at(node.at("speakerActor")).value("name",node.at("speakerActor").get<std::string>());
    return {};
}

GraphView::GraphView(const Json& document) {
    if (!document.contains("nodes") || !document.contains("chapters")) return;
    const auto& nodes=document.at("nodes");
    for (std::size_t i=0; i<nodes.size(); ++i) ids_.emplace(nodes[i].at("id"),static_cast<Id>(i+1));
    for (const auto& chapter : document.at("chapters")) {
        for (const auto& scene : chapter.at("scenes")) {
            for (const auto& name : scene.at("nodes")) {
                const auto id=find(name);
                sections_.emplace(id,Section{chapter.at("title"),scene.at("title"),order_.size()});
                order_.push_back(id);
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

void GraphView::setReport(Json result) {
    report_=std::move(result);
    issue=-1;
    filter=0;
    tones_.clear();
    graph_={};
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
    if (first==first_ && !graph_.nodes.empty()) return graph_;
    first_=first;
    graph_={};
    const auto last=std::min(first_+pageSize,order_.size());
    std::uint32_t edgeId=0;
    for (auto i=first_; i<last; ++i) {
        const auto id=order_[i];
        const auto& node=document.at("nodes").at(id-1);
        ui::NodeGraphNode card;
        card.id=id;
        card.title=node.at("id");
        card.type=section(id);
        card.badge=graphSpeaker(document,node);
        card.tone=node.contains("choices") ? ui::GraphTone::Amber : ui::GraphTone::Accent;
        if (node.value("ending",false)) { card.badge="END"; card.tone=ui::GraphTone::Violet; }
        if (tones_.count(id)) card.tone=tones_.at(id);
        card.inputs.push_back({1,"target"});
        const auto add=[&](const Json& route, Id port, std::string label, const char* key="next") {
            auto target=route.value(key,"");
            if (route.contains("link")) {
                const auto name=route.at("link").get<std::string>();
                target=document.at("links").at(name).at("resume");
                label+="  /  "+name;
            }
            const auto dest=find(target);
            if (dest!=ui::noGraphId) {
                const auto rank=sections_.at(dest).rank;
                if (rank>=first_ && rank<last)
                    graph_.edges.push_back({++edgeId,id,dest,port,ui::GraphEdgeStyle::Explicit,rank<=i});
                else label=target+"  /  "+label;
            }
            card.outputs.push_back({port,std::move(label)});
        };
        if (!node.value("ending",false))
            add(node,node.contains("link") ? 2 : 1,node.contains("link") ? "activity" : node.contains("next") ? "next" : "+ next");
        if (node.contains("choices")) {
            Id port=100;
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
                if (!area.contains("source") || area.at("source")==card.title)
                    add(area,port,"@ "+area.value("label",area.at("id").get<std::string>()),"node");
                ++port;
            }
        }
        graph_.nodes.push_back(std::move(card));
    }
    return graph_;
}
} // namespace azurerender::story
