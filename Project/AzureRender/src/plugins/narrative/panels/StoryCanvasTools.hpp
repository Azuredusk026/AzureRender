#pragma once
#include "StoryNodeEdit.hpp"
#include <array>
#include <memory>
#include <nlohmann/json.hpp>

namespace azurerender {
struct EditorViewportCanvas;
namespace narrative { class PreviewDraft; }
class GameUiPreview;
namespace story {
class LayoutPreview;

// Only gesture data survives a frame. The viewport and its UI remain
// borrowed explicitly during a single overlay call.
class HotspotTool {
public:
    bool busy() const { return state_.drag>=0; }
    void cancel() { state_.drag=-1; state_.create=false; }
    void draw(const NodeEdit&,const nlohmann::json& document);
    void overlay(const NodeEdit&,const nlohmann::json& document,const EditorViewportCanvas&);
private:
    void commit(const NodeEdit&,const char* action,const nlohmann::json& value);
    struct State {
        nlohmann::json original,draft,drawn;
        std::string selected,node;
        int drag=-1; // -1 idle, 0 move, 1..4 corners, 5 draw.
        bool create=false;
        std::array<float,2> start{};
        std::array<float,4> rect{};
    } state_;
};

class LayoutTool {
public:
    bool busy() const;
    GameUiPreview* preview() const;
    void draw(const NodeEdit&,const nlohmann::json& document);
    void overlay(const NodeEdit&,const nlohmann::json& document,const EditorViewportCanvas&);
private:
    void commit(const NodeEdit&,const nlohmann::json& document,bool reset=false);
    std::shared_ptr<LayoutPreview> preview_;
};

struct PoseDrag {
    std::string actor, node;
    std::array<float,2> pointer{}, last{}, offset{}, units{};
    float scale=1;
    bool busy() const { return !actor.empty(); }
    nlohmann::json value;
    std::shared_ptr<narrative::PreviewDraft> preview;
};
} // namespace story
} // namespace azurerender
