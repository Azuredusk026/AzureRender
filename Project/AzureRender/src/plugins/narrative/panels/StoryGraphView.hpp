#pragma once
#include "ui/NodeGraphCanvas.hpp"
#include <nlohmann/json.hpp>
#include <array>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace azurerender::narrative { class NarrativeCommandRegistry; struct Port; }
namespace azurerender::story {
// Per-editor presentation cache. IDs stay anchored to the source array,
// while paging and feedback routing follow chapter/scene reading order.
class GraphView {
public:
    using Json=nlohmann::json;
    using Id=ui::NodeGraphId;
    static constexpr std::size_t pageSize=48;
    struct Route {
        Id port, target;
        std::string label;
    };
    using Catalog=std::shared_ptr<const narrative::NarrativeCommandRegistry>;
    explicit GraphView(const Json& snapshot, Catalog catalog = {}, Json positions=Json::object(), bool standalone=false);
    bool standalone() const { return standalone_; }
    const Catalog& catalog() const { return catalog_; }
    const std::vector<narrative::Port>& inputs(const Json& node) const;
    // Prefix sums index schema inputs in reading order.
    struct Address { Id node; std::size_t port; };
    std::size_t inputCount() const { return inputOffsets_.back(); }
    Address inputAt(std::size_t position) const;
    std::size_t firstInput(Id id) const;
    Json connect(const Json& nodes, Id from, Id output, Id to, Id input) const;
    Json incident(const Json& document, Id node, Id port, bool output) const;
    std::string destination(const Json& edge) const;
    void setReport(Json result);
    Id find(const std::string& name) const;
    std::string section(Id id) const;
    const ui::NodeGraphViewData& page(const Json& document, Id selected, Id pinned=ui::noGraphId);
    const Json& report() const { return report_; }
    const std::vector<Id>& order() const { return order_; }
    std::size_t first() const { return pages_[active_].first; }

    // The review cursor is local to the modal. Only "Go to line" commits
    // a selection to the writer and the actual stage preview.
    void openReview(const std::string& current);
    void visit(Id id, bool remember=true);
    bool back();
    bool canGoBack() const { return !trail_.empty(); }
    const std::vector<Route>& routes(Id source) const;
    std::vector<Id> matches(const Json& document, const std::string& query) const;
    void searchReview(const Json& document);
    void stepMatch(int direction);
    std::size_t hitIndex() const;
    std::vector<Id> hits;
    ui::NodeGraphCanvasState review;
    int issue=-1, filter=0;
    ImGuiTextFilter search,routeFilter;
    std::string createFilter;
private:
    Id targetPort(const Json& destination, const Json& route) const;
    struct Section {
        std::string chapter, scene;
        std::size_t rank;
    };
    Catalog catalog_;
    Json positions_;
    bool standalone_ = false;
    std::vector<std::string> hotspots_;
    std::map<std::string,std::string> resumes_;
    std::map<std::string,std::vector<std::string>> activities_;
    std::vector<std::size_t> inputOffsets_{0};
    Json report_;
    std::map<std::string,Id> ids_;
    std::map<Id,Section> sections_;
    std::map<Id,ui::GraphTone> tones_;
    std::vector<Id> order_, trail_;
    // The writer and the review modal can show different parts of the book
    // in one frame. They share a page whenever their cursors coincide.
    struct Page {
        std::size_t first=0;
        Id pinned=ui::noGraphId;
        ui::NodeGraphViewData graph;
        std::map<Id,std::vector<Route>> routes;
    };
    std::array<Page,2> pages_;
    std::size_t active_=0;
};
// Keep the heading and first ports legible on very tall branch nodes.
void frameTallNode(const ui::NodeGraphViewData&, ui::NodeGraphCanvasState&, float logicalHeight);
std::string graphSpeaker(const nlohmann::json& document, const nlohmann::json& node);
} // namespace azurerender::story
