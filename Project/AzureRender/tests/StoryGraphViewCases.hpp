#pragma once
#include "editor/panels/StoryGraphView.hpp"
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
    view.setReport({{"issues",Json::array({{{"severity","error"},{"node","id-4095"}}})}});
    const auto& last=view.page(doc,view.find("id-4095"));
    if (last.nodes.back().id!=4096 || last.nodes.back().tone!=ui::GraphTone::Rose ||
        last.nodes.size()>View::pageSize || view.first()+last.nodes.size()!=4096 ||
        ui::NodeGraphCanvas::layout(last).nodes.size()!=last.nodes.size())
        throw std::runtime_error("Scoped graph did not focus on the last page");
}
} // namespace azurerender::diagnostics_test
