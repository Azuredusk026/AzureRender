#pragma once

#include "extensions/IEditorPanel.hpp"
#include "StoryCanvasTools.hpp"
#include "StoryAssetBar.hpp"
#include "StoryLineInspector.hpp"
#include "StoryCommandPanel.hpp"
#include "StoryWritingTools.hpp"
#include "StoryTimelinePanel.hpp"
#include "ui/NodeGraphCanvas.hpp"

namespace azurerender {

class NarrativeWorkspace final : public IEditorPanel {
public:
    explicit NarrativeWorkspace(EditorSession& session) : session_(&session) {}
    std::string_view id() const noexcept override { return "story-writing"; }
    std::string_view title() const noexcept override { return "Story Graph"; }
    void draw(PanelContext&) override;
    void drawCanvas(const EditorViewportCanvas&);
    void endFrame();
    nlohmann::json timelineObservation() const;
    nlohmann::json graphObservation() const;
    GameUiPreview* uiPreview();

private:
    EditorSession* session_;
    bool expanded_ = false;
    bool arrangeStage_ = false;
    ImGuiID stageDock_ = 0;
    float previousWidth_ = 0.F, stageWidth_ = 0.F;
    void arrangeStage(float dpi);
    story::AssetBar assets_;
    std::string storyAsset_;
    int storyLanguage_ = -1;
    float graphDpi_ = 0.F;
    nlohmann::json storySnapshot_;
    std::uint64_t storySnapshotRevision_=0;
    std::string storyDraftNode_, locateNode_, pinnedNode_;
    story::LineInspector inspector_;
    story::PoseDrag pose_;
    story::CommandPanel commands_;
    story::NodeEdit nodeEdit(const EditorPanelUi& ui) {
        return {*session_,ui,storyDraftNode_,storyError_,storySnapshotRevision_,&locateNode_};
    }
    std::shared_ptr<story::ChoiceDraft> storyChoices_;
    std::shared_ptr<story::VariableDraft> storyVariables_;
    std::shared_ptr<story::CastDraft> storyCastDraft_;
    ImGuiTextFilter storyGraphSearch_;
    enum class StoryMode { Writing, Timeline, Explore, Layout };
    StoryMode storyMode_ = StoryMode::Writing;
    std::string storyDocumentId_;
    int storyActiveFrame_ = -2;
    story::TimelineState storyTimeline_;
    story::HotspotTool hotspots_;
    story::LayoutTool layout_;
    std::string storyError_;
    ui::NodeGraphCanvasState storyGraphState_;
    std::shared_ptr<story::GraphView> storyGraph_;
    story::Tool drawStoryToolbar(const story::NodeEdit&,const nlohmann::json& line,bool idle,bool layered,bool compact);
    void setStoryMode(StoryMode);
    void drawStoryWritingPanel(const EditorPanelUi&);
};
} // namespace azurerender
