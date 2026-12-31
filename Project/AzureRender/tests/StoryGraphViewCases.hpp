#pragma once
#include "plugins/narrative/panels/StoryGraphView.hpp"
#include <stdexcept>

namespace azurerender::diagnostics_test {
inline void graphPages() {
    using Json=nlohmann::json;
    using View=story::GraphView;
    auto rows=Json::array(), ids=Json::array();
    for (std::size_t i=0; i<4096; ++i) {
        auto id="id-"+std::to_string(i);
        rows.push_back({{"id",id},{"next","id-"+std::to_string((i+1)%4096)}});
        ids.push_back(id);
    }
    std::swap(ids[1],ids[3]);
    rows[0].erase("next");
    rows[0]["choices"]=Json::array({{{"text","go"},{"next","id-1"}}});
    const Json doc={{"nodes",std::move(rows)},{"hotspots",Json::array({{{"id","hit"},{"node","id-4"},{"source","id-2"}}})},
                    {"chapters",Json::array({{{"title","Book"},{"scenes",Json::array({
                        {{"title","A"},{"nodes",std::move(ids)}}})}}})}};
    View view(doc);
    const auto& graph=view.page(doc,1);
    if (graph.nodes.size()!=View::pageSize || graph.nodes[1].id!=4 ||
        graph.nodes[0].tone!=ui::GraphTone::Amber || view.section(4)!="Book / A" ||
        graph.edges.size()!=View::pageSize || ui::NodeGraphCanvas::layout(graph).nodes.size()!=View::pageSize)
        throw std::runtime_error("Invalid route, hotspot or view order");
    view.openReview("id-0");
    if (view.review.selectedNode!=1 || view.review.focus!=ui::GraphFocus::Selected)
        throw std::runtime_error("Long chapters opened at unreadable overview scale");
    const auto routes = view.routes(1);
    if (routes.size()!=1 || routes.front().port!=100 || routes.front().target!=2 ||
        view.routes(48).size()!=1 || view.routes(48).front().target!=49 ||
        view.routes(3).size()!=2 || view.routes(3).back().port!=1000)
        throw std::runtime_error("Choice, hotspot or cross-page destination lost its source port");
    view.visit(49);
    const auto& second = view.page(doc,49);
    if (&graph==&second || graph.nodes.front().id!=1 || second.nodes.front().id!=49 ||
        &view.page(doc,1)!=&graph || &view.page(doc,49)!=&second)
        throw std::runtime_error("Review displaced the writer's active graph page");
    if (!view.back() || view.review.selectedNode!=1 || view.back() || view.page(doc,1).nodes.front().id!=1)
        throw std::runtime_error("Graph history did not restore the preceding page");
    const auto& cross=view.page(doc,49,48);
    if (view.incident(doc,49,1,false)!=view.incident(doc,48,1,true) ||
        view.incident(doc,49,1,false)!=Json::array({{{"node","id-47"}}}))
        throw std::runtime_error("A page boundary hid an incident wire");
    if (cross.nodes.size()!=View::pageSize+1 || cross.nodes.front().id!=48 || cross.edges.front().to!=49 ||
        cross.edges.front().from!=48 || ui::NodeGraphCanvas::layout(cross).nodes.size()!=View::pageSize+1)
        throw std::runtime_error("Pinned source or cross-page wire missing");
    auto linked=doc;
    linked["links"]["quest"]={{"resume","id-1"}};
    auto& choice=linked["nodes"][0]["choices"][0];
    choice.erase("next");
    choice["link"]="quest";
    View activity(linked);
    const auto& scene=activity.page(linked,1);
    const auto request=activity.connect(linked.at("nodes"),1,100,2,2);
    if (activity.incident(linked,2,2,false)!=Json::array({{{"node","id-0"},{"choice",0}}}) ||
        scene.edges.front().input!=2 || request.at("link")!="quest" || request.at("next")!="id-1" ||
        activity.destination(choice)!="id-1" || ui::NodeGraphCanvas::layout(scene).nodes.size()!=View::pageSize)
        throw std::runtime_error("Activity input lost its resume or intent");
    view.search = "id-4";
    view.searchReview(doc);
    if (view.review.selectedNode!=5 || view.hits.size()!=207 || view.hitIndex()!=0)
        throw std::runtime_error("Unexpected cross-page search matches");
    view.stepMatch(-1);
    if (view.review.selectedNode!=4096 || view.hitIndex()!=206)
        throw std::runtime_error("Search did not wrap to the last section");
    view.stepMatch(1);
    if (view.review.selectedNode!=5 || view.hitIndex()!=0)
        throw std::runtime_error("Search lost the first match");
    view.search = "go";
    view.searchReview(doc);
    if (view.hits.size()!=1 || view.hits.front()!=1)
        throw std::runtime_error("Choice label missing from cross-page search");
    view.search = "absent";
    view.searchReview(doc);
    view.stepMatch(1);
    if (!view.hits.empty() || view.review.selectedNode!=1)
        throw std::runtime_error("An empty match list moved the cursor");
    view.setReport({{"issues",Json::array({{{"severity","error"},{"node","id-4095"}}})}});
    const auto& last=view.page(doc,view.find("id-4095"));
    if (last.nodes.back().id!=4096 || last.nodes.back().tone!=ui::GraphTone::Rose ||
        last.nodes.size()>View::pageSize || view.first()+last.nodes.size()!=4096 ||
        ui::NodeGraphCanvas::layout(last).nodes.size()!=last.nodes.size())
        throw std::runtime_error("Scoped graph did not focus on the last page");

    auto tall=doc;
    auto& choices=tall["nodes"][0]["choices"];
    for (int i=1; i<512; ++i) choices.push_back({{"text","choice "+std::to_string(i)},{"next","id-4095"}});
    View large(tall);
    large.openReview("id-0");
    const auto& page=large.page(tall,large.review.selectedNode);
    story::frameTallNode(page,large.review,420);
    const auto bounds=ui::NodeGraphCanvas::layout(page).nodes.front();
    const auto header=bounds.min.y*large.review.zoom+large.review.panY+210.F;
    if (large.review.focus!=ui::GraphFocus::None || large.review.zoom<1.F || header<0 || header>30 ||
        large.routes(1).size()!=512 || large.routes(1).back().port!=611 || large.routes(1).back().target!=4096)
        throw std::runtime_error("Tall choices should retain readable headers and the last cross-page port");
    large.review.focus=ui::GraphFocus::FitAll;
    story::frameTallNode(page,large.review,420);
    if (large.review.focus!=ui::GraphFocus::FitAll)
        throw std::runtime_error("Explicit page overview was overridden");
}
} // namespace azurerender::diagnostics_test
