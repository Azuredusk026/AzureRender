#include "NarrativeWorkspace.hpp"
#include "ui/Containers.hpp"

namespace azurerender {
void NarrativeWorkspace::draw(PanelContext& context) {
    dpi_ = context.ui().dpi;
    ImGui::SetNextWindowSize({980 * dpi_, 720 * dpi_}, ImGuiCond_FirstUseEver);
    ui::WindowScope window("Story Writing###story-writing", session_->workspace().open("story-writing"));
    if (!window) return;
    ui_ = &context.ui();
    drawStoryWritingPanel();
    ui_ = nullptr;
}

void NarrativeWorkspace::endFrame() {
    if (storyActiveFrame_ != ImGui::GetFrameCount() || session_->playing() || session_->building()) {
        storyLayout_.reset();
        auto& timeline = storyTimeline_;
        if (timeline.preview && storyDocumentId_ == session_->context().documentId() && storySnapshot_.contains("document") &&
            narrative::sequence(*session_).scene()) {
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
