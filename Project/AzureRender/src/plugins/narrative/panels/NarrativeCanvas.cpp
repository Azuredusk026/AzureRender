#include "NarrativeWorkspace.hpp"

namespace azurerender {
void NarrativeWorkspace::drawCanvas(const EditorViewportCanvas& canvas) {
    const auto hovered = canvas.hovered;
    const auto sampling = canvas.sampling;
    ui_ = &canvas.ui;
    dpi_ = canvas.ui.dpi;
    gameUi_ = canvas.gameUi;
    viewportWidth_ = canvas.width;
    viewportHeight_ = canvas.height;
    imageRect_ = canvas.image;
    const ImVec2 imageSize(imageRect_[2], imageRect_[3]);
    if (sampling && storyMode_ == StoryMode::Layout && storyActiveFrame_ >= ImGui::GetFrameCount()-1 &&
        storyDocumentId_ == session_->context().documentId() && !session_->building() && storySnapshot_.contains("document") &&
        imageSize.x > 0 && imageSize.y > 0) drawStoryLayoutOverlay(hovered);
    if (sampling && storyMode_ == StoryMode::Explore && storyActiveFrame_ >= ImGui::GetFrameCount() - 1 &&
        storyDocumentId_ == session_->context().documentId() && !session_->building() && storySnapshot_.contains("document") &&
        !storyDraftNode_.empty() && imageSize.x > 0 && imageSize.y > 0) {
        drawStoryHotspotOverlay(hovered);
    } else if (storyHotspot_.drag >= 0) {
        storyHotspot_.drag = -1;
        storyHotspot_.create = false;
    }
    // Story v2 poses use the same production edit operation as the inspector.
    // Dragging the preview keeps the authored document and its undo history in sync.
    if (hovered && storyMode_ == StoryMode::Writing && storyActiveFrame_ >= ImGui::GetFrameCount() - 1 &&
        storyDocumentId_ == session_->context().documentId() && !session_->playing() && !session_->building() &&
        storySnapshot_.contains("document") &&
        !storyDraftNode_.empty() && imageSize.x > 0 && imageSize.y > 0) {
        const auto& story = storySnapshot_.at("document");
        const auto& nodes = story.at("nodes");
        const auto found = std::find_if(nodes.begin(), nodes.end(), [&](const auto& item) {
            return item.value("id", std::string{}) == storyDraftNode_; });
        if (found != nodes.end() && found->contains("actors") && !found->at("actors").empty()) {
            const auto& actor = found->at("actors").front();
            const auto actorId = actor.value("actor", std::string{});
            const auto initialOffset = actor.value("offset", nlohmann::json::array({0.0, 0.0}));
            const float initialX = initialOffset.is_array() && initialOffset.size() == 2 ? initialOffset[0].get<float>() : 0.F;
            const float initialY = initialOffset.is_array() && initialOffset.size() == 2 ? initialOffset[1].get<float>() : 0.F;
            const float initialScale = actor.value("scale", 1.F);
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                storyViewportPoseDrag_ = true;
                storyViewportPoseStartX_ = initialX;
                storyViewportPoseStartY_ = initialY;
                storyViewportPoseStartScale_ = initialScale;
                storyViewportPoseDragX_ = storyViewportPoseDragY_ = 0.F;
            }
            if (storyViewportPoseDrag_ && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                const auto& dragIo = ImGui::GetIO();
                storyViewportPoseDragX_ += dragIo.MouseDelta.x;
                storyViewportPoseDragY_ += dragIo.MouseDelta.y;
                const float x = storyViewportPoseStartX_ + storyViewportPoseDragX_ * 2.F;
                const float y = storyViewportPoseStartY_ + storyViewportPoseDragY_ * 2.F;
                const float scale = ImGui::GetIO().KeyShift
                    ? std::clamp(storyViewportPoseStartScale_ + storyViewportPoseDragX_ / std::max(imageSize.x, 1.F) * 2.F, .01F, 100.F)
                    : storyViewportPoseStartScale_;
                session_->edit("story.node.pose.patch", {{"node", storyDraftNode_}, {"actor", actorId},
                    {"value", {{"offset", {x, y}}, {"scale", scale}}}}, "story.viewport.pose");
            }
            if (storyViewportPoseDrag_ && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                storyViewportPoseDrag_ = false;
                session_->edit("history.end-edit");
            }
        }
    } else if (storyViewportPoseDrag_ && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        storyViewportPoseDrag_ = false;
        session_->edit("history.end-edit");
    }
    gameUi_ = nullptr;
    ui_ = nullptr;
}
} // namespace azurerender
