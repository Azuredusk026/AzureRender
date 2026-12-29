#pragma once

#include "plugins/narrative/NarrativeDocument.hpp"
#include "StoryLineInspector.hpp"
#include "editor/EditorSession.hpp"
#include "runtime/GameUi.hpp"
#include "ui/NodeGraphCanvas.hpp"
#include <imgui.h>

namespace azurerender {
class GameUiPreview;
namespace story { class TimelineAudition; class GraphView; class LayoutPreview; struct CommandDraft; struct ChoiceDraft; struct VariableDraft; struct CastDraft; }

class NarrativeWorkspace final : public IEditorPanel {
public:
    explicit NarrativeWorkspace(EditorSession& session) : session_(&session) {}
    std::string_view id() const noexcept override { return "story-writing"; }
    std::string_view title() const noexcept override { return "Story Writing"; }
    void draw(PanelContext&) override;
    void drawCanvas(const EditorViewportCanvas&);
    void endFrame();
    nlohmann::json timelineObservation() const;
    GameUiPreview* uiPreview();

private:
    void observeWidget(const std::string& id) { ui_->observe(id); }
    void observeWidget(const std::string& id, const std::array<float,4>& rect) { ui_->observeRect(id, rect); }
    EditorSession* session_;
    const EditorPanelUi* ui_ = nullptr;
    GameUi* gameUi_ = nullptr;
    std::array<float,4> imageRect_{};
    std::uint32_t viewportWidth_ = 0, viewportHeight_ = 0;
    float dpi_ = 1;
    bool expanded_ = false;
    nlohmann::json storySnapshot_;
    std::uint64_t storySnapshotRevision_=0;
    std::string storyDraftNode_;
    story::LineInspector inspector_;
    bool storyViewportPoseDrag_=false;
    float storyViewportPoseStartX_=0, storyViewportPoseStartY_=0, storyViewportPoseStartScale_=1;
    float storyViewportPoseDragX_=0, storyViewportPoseDragY_=0;
    std::shared_ptr<story::CommandDraft> commands_;
    story::NodeEdit nodeEdit() {
        return {*session_,*ui_,storyDraftNode_,storyError_,storySnapshotRevision_};
    }
    bool drawCommandCatalog(const nlohmann::json& node);
    void drawCommandInspector(const nlohmann::json& node, const nlohmann::json& nodes);
    std::shared_ptr<story::ChoiceDraft> storyChoices_;
    std::shared_ptr<story::VariableDraft> storyVariables_;
    std::shared_ptr<story::CastDraft> storyCastDraft_;
    std::string storyGraphSearch_;
    enum class StoryMode { Writing, Timeline, Explore, Layout };
    StoryMode storyMode_ = StoryMode::Writing;
    std::string storyDocumentId_;
    int storyActiveFrame_ = -2;
    struct StoryTimelineState {
        std::string node, actor, lane, audio;
        std::shared_ptr<story::TimelineAudition> audition;
        unsigned cueStarts = 0;
        bool sound = true;
        int selected = -1, lanePage = 0;
        bool running = false, scrubbing = false, drag = false, preview = false, resize = false;
        double time = 0, duration = 1, mouseX = 0, start = 0, requested = -1;
        nlohmann::json original, draft;
    } storyTimeline_;
    struct StoryHotspotState {
        nlohmann::json original, draft, drawn;
        std::string selected, node;
        int drag = -1; // -1 idle, 0 move, 1..4 corners, 5 draw.
        bool create = false;
        std::array<float, 2> start{};
        std::array<float, 4> rect{};
    } storyHotspot_;
    std::string storyError_;
    ui::NodeGraphCanvasState storyGraphState_;
    std::shared_ptr<story::GraphView> storyGraph_;
    std::shared_ptr<story::LayoutPreview> storyLayout_;
    void drawStoryLayout(const nlohmann::json& document);
    void drawStoryLayoutOverlay(bool hovered);
    void commitStoryLayout(bool reset=false);
    void drawStoryWritingPanel();
    void drawWritingTools(const nlohmann::json& document);
    std::string drawStoryChecks(bool idle);
    void drawStoryCast(const nlohmann::json& document,const nlohmann::json& node,bool idle);
    std::string drawStoryVariables(const nlohmann::json& document,const nlohmann::json& node,bool idle);
    void drawStoryChoices(const nlohmann::json& document,const nlohmann::json& node,bool idle);
    void drawStoryTimeline(const nlohmann::json& document, const nlohmann::json& node);
    void drawStoryHotspots(const nlohmann::json& document);
    void drawStoryHotspotOverlay(bool hovered);
    void commitStoryHotspot(const char* action, const nlohmann::json& value);
};
} // namespace azurerender
