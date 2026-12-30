#include "NarrativeWorkspace.hpp"
#include "plugins/narrative/NarrativeDocument.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include <imgui.h>
#include "ui/Containers.hpp"

namespace azurerender {
void NarrativeWorkspace::draw(PanelContext& context) {
    const auto dpi = context.ui().dpi;
    ImGui::SetNextWindowSize({980 * dpi, 720 * dpi}, ImGuiCond_FirstUseEver);
    ui::WindowScope window("Story Writing###story-writing", session_->workspace().open("story-writing"));
    if (!window) return;
    if (expanded_ && !session_->playing() && !session_->building()) {
        // Leave the dock tree intact. An expanded workspace gets its own
        // transient window so closing it restores the exact panel layout.
        const auto* view = ImGui::GetMainViewport();
        const auto padding = 16.F*dpi;
        const auto top = 72.F*dpi;
        ImGui::SetNextWindowPos({view->WorkPos.x+padding,view->WorkPos.y+top});
        ImGui::SetNextWindowSize({view->WorkSize.x-2*padding,view->WorkSize.y-top-2*padding});
        ui::WindowScope desk("Story Writing###narrative-workspace",&expanded_,
            ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize);
        if (desk) drawStoryWritingPanel(context.ui());
    } else drawStoryWritingPanel(context.ui());
}

void NarrativeWorkspace::endFrame() {
    if (pose_.busy() && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) pose_={};
    if (storyActiveFrame_ != ImGui::GetFrameCount() || session_->playing() || session_->building()) {
        layout_={};
        hotspots_.cancel();
        pose_={};
        storyTimeline_.stop();
    }
}

GameUiPreview* NarrativeWorkspace::uiPreview() {
    if (storyMode_!=StoryMode::Layout || session_->playing() || session_->building() ||
        storyDocumentId_!=session_->context().documentId()) return nullptr;
    return layout_.preview();
}

nlohmann::json NarrativeWorkspace::timelineObservation() const {
    return storyMode_==StoryMode::Timeline ? storyTimeline_.observation() : nlohmann::json(nullptr);
}
} // namespace azurerender
