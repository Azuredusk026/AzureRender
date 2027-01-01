#include "NarrativeWorkspace.hpp"
#include "plugins/narrative/NarrativeDocument.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include <algorithm>
#include <cmath>
#include <imgui_internal.h>
#include "ui/Containers.hpp"
#include "ui/localization/Localization.hpp"

namespace azurerender {
// Move the graph only when an explicit view change needs the scene behind its tab.
// Leave user-split and floating workspaces in place.
void NarrativeWorkspace::arrangeStage(float dpi) {
    arrangeStage_=false;
    const auto* viewport=ImGui::FindWindowByName("###viewport");
    const auto* inspector=ImGui::FindWindowByName("###inspector");
    const auto* panel=ImGui::FindWindowByName("###story-writing");
    if (!panel || !viewport || !viewport->DockId || !panel->DockId) return;
    if (storyMode_==StoryMode::Writing) {
        if (stageDock_ && panel->DockId==stageDock_ && panel->DockNode) {
            const auto& size=panel->DockNode->Size;
            if (previousWidth_>0 && std::abs(size.x-stageWidth_)<2.F)
                ImGui::DockBuilderSetNodeSize(stageDock_,{previousWidth_,size.y});
            ImGui::SetNextWindowDockID(viewport->DockId);
            ImGui::SetNextWindowFocus();
        }
        stageDock_=0;
        return;
    }
    if (!narrative::source(*session_).asset().empty() || panel->DockId!=viewport->DockId ||
        !inspector || !inspector->DockNode || inspector->DockId==viewport->DockId) return;
    const auto* dock=inspector->DockNode;
    const auto* parent=dock->ParentNode;
    const auto screen=ImGui::GetMainViewport()->Size;
    const auto defaults=EditorWorkspace::layout(screen.x,screen.y,dpi);
    stageDock_=dock->ID;
    previousWidth_=0.F;
    if (parent && parent->SplitAxis==ImGuiAxis_X && parent->ChildNodes[1]==dock &&
        parent->ChildNodes[0]->HasCentralNodeChild && std::abs(dock->Size.x-defaults.right)<2.F) {
        stageWidth_=std::min(490.F*dpi,parent->Size.x*.38F);
        if (stageWidth_>dock->Size.x && dock->Size.y>0) {
            previousWidth_=dock->Size.x;
            ImGui::DockBuilderSetNodeSize(stageDock_,{stageWidth_,dock->Size.y});
        }
    }
    ImGui::SetNextWindowDockID(stageDock_);
    ImGui::SetNextWindowFocus();
    session_->workspace().requestPanelFocus("viewport");
}

void NarrativeWorkspace::draw(PanelContext& context) {
    const auto dpi = context.ui().dpi;
    if (arrangeStage_) arrangeStage(dpi);
    ImGui::SetNextWindowSize({980 * dpi, 720 * dpi}, ImGuiCond_FirstUseEver);
    ui::WindowScope window(ui::tr("Story Graph###story-writing"), session_->workspace().open("story-writing"));
    if (!window) return;
    if (expanded_ && !session_->playing() && !session_->building()) {
        // Leave the dock tree intact. An expanded workspace gets its own
        // transient window so closing it restores the exact panel layout.
        const auto* view = ImGui::GetMainViewport();
        const auto padding = 16.F*dpi;
        const auto top = 72.F*dpi;
        ImGui::SetNextWindowPos({view->WorkPos.x+padding,view->WorkPos.y+top});
        ImGui::SetNextWindowSize({view->WorkSize.x-2*padding,view->WorkSize.y-top-2*padding});
        ui::WindowScope desk(ui::tr("Story Graph###narrative-workspace"),&expanded_,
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

nlohmann::json NarrativeWorkspace::graphObservation() const {
    const auto& canvas=storyGraphState_;
    return {{"node",storyDraftNode_},{"asset",storyAsset_},{"zoom",canvas.zoom},
            {"pan",{canvas.panX,canvas.panY}},{"selection",canvas.selection},
            {"contextGraphPos",{canvas.contextGraphPos.x,canvas.contextGraphPos.y}}};
}
} // namespace azurerender
