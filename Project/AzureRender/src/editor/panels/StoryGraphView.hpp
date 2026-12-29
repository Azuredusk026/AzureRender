#pragma once
#include "ui/NodeGraphCanvas.hpp"
#include <nlohmann/json.hpp>
#include <map>
#include <string>
#include <vector>

namespace azurerender::story {
// Per-editor presentation cache. IDs stay anchored to the source array,
// while paging and feedback routing follow chapter/scene reading order.
class GraphView {
public:
    using Json=nlohmann::json;
    using Id=ui::NodeGraphId;
    static constexpr std::size_t pageSize=48;
    explicit GraphView(const Json& snapshot);
    void setReport(Json result);
    Id find(const std::string& name) const;
    std::string section(Id id) const;
    const ui::NodeGraphViewData& page(const Json& document, Id selected);
    const Json& report() const { return report_; }
    const std::vector<Id>& order() const { return order_; }
    std::size_t first() const { return first_; }

    ui::NodeGraphCanvasState review;
    int issue=-1, filter=0;
    std::string search;
private:
    struct Section {
        std::string chapter, scene;
        std::size_t rank;
    };
    Json report_;
    std::map<std::string,Id> ids_;
    std::map<Id,Section> sections_;
    std::map<Id,ui::GraphTone> tones_;
    std::vector<Id> order_;
    std::size_t first_=0;
    ui::NodeGraphViewData graph_;
};
std::string graphSpeaker(const nlohmann::json& document, const nlohmann::json& node);
} // namespace azurerender::story
