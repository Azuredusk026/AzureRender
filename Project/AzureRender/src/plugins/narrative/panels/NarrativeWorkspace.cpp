#include "NarrativeWorkspace.hpp"
#include "ui/Containers.hpp"

namespace azurerender {
void NarrativeWorkspace::draw(PanelContext& context) {
    dpi_ = context.ui().dpi;
    ImGui::SetNextWindowSize({980 * dpi_, 720 * dpi_}, ImGuiCond_FirstUseEver);
    ui::WindowScope window("Story Writing###story-writing", session_->workspace().open("story-writing"));
    if (!window) return;
    ui_ = &context.ui();
    if (expanded_ && !session_->playing() && !session_->building()) {
        // Leave the dock tree intact. An expanded workspace gets its own
        // transient window so closing it restores the exact panel layout.
        const auto* view = ImGui::GetMainViewport();
        const auto padding = 16.F*dpi_;
        const auto top = 72.F*dpi_;
        ImGui::SetNextWindowPos({view->WorkPos.x+padding,view->WorkPos.y+top});
        ImGui::SetNextWindowSize({view->WorkSize.x-2*padding,view->WorkSize.y-top-2*padding});
        ui::WindowScope desk("Story Writing###narrative-workspace",&expanded_,
            ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize);
        if (desk) drawStoryWritingPanel();
    } else drawStoryWritingPanel();
    ui_ = nullptr;
}

void NarrativeWorkspace::endFrame() {
    if (storyActiveFrame_ != ImGui::GetFrameCount() || session_->playing() || session_->building()) {
        storyLayout_.reset();
        auto& timeline = storyTimeline_;
        if (timeline.preview && storyDocumentId_ == session_->context().documentId() && storySnapshot_.contains("document") &&
            narrative::sequence(*session_).graph()) {
            narrative::sequence(*session_).reload(storySnapshot_.at("document"));
        }
        timeline.audition.reset();
        timeline.running = timeline.drag = timeline.scrubbing = timeline.preview = false;
    }
}

nlohmann::json NarrativeWorkspace::timelineObservation() const {
    if (storyMode_ == StoryMode::Timeline) return {
        {"node", storyTimeline_.node}, {"running", storyTimeline_.running}, {"seconds", storyTimeline_.time},
        {"audition", bool(storyTimeline_.audition)}, {"audioStarts", storyTimeline_.cueStarts}};
    return nullptr;
}
} // namespace azurerender
