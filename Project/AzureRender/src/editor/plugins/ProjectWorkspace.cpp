#include "editor/ImGuiEditorLayer.hpp"
#include "editor/workbench/WorkbenchPresetService.hpp"
#include "foundation/Environment.hpp"
#include "ui/Widgets.hpp"
#include "ui/Containers.hpp"
#include "ui/UiScopes.hpp"
#include "ui/localization/Localization.hpp"

#ifdef AZURERENDER_HAS_IMGUI
#include <imgui_internal.h>
#include <algorithm>
#include <cmath>
#include <fstream>

namespace azurerender {
void ImGuiEditorLayer::updateProjectWorkspace(bool initial) {
    const bool enabled=session_->projectView().enabled();
    const auto* layout = session_->projectView().layout();
    if(!initial && projectWorkspace_==enabled && (!enabled || layoutDirectory_.filename()==layout)) return;
    if(!initial) {
        ImGui::SaveIniSettingsToDisk(iniPath_.c_str());
        workspace_.save(layoutDirectory_);
        ImGui::ClearIniSettings();
        dockingLayoutInitialized_=false;
    }
    projectWorkspace_=enabled;

    layoutDirectory_=enabled?configDirectory_/layout:configDirectory_;
    std::filesystem::create_directories(layoutDirectory_);
    const bool restored=workspace_.load(layoutDirectory_);
    if(!restored) workspace_.resetForProject();
    for(const auto& [category,policy]:workspace_.overlayPolicies)
        if(session_->viewportOverlays().contains(category)) session_->viewportOverlayPolicies()[category]=policy;
    iniPath_=(layoutDirectory_/"layout.ini").u8string();
    if(restored && std::filesystem::exists(layoutDirectory_/"layout.ini")) {
        std::ifstream file(layoutDirectory_/"layout.ini");
        std::string contents((std::istreambuf_iterator<char>(file)),{});
        if(contents.find("[Docking][Data]")!=std::string::npos)
            ImGui::LoadIniSettingsFromMemory(contents.c_str());
        else {
            workspace_.diagnostic=ui::tr("Invalid docking data. Default layout loaded.");
            workspace_.resetForProject();
        }
    } else if(!initial) workspaceRebuildRequested_=true;
    if (!restored && initial)
        if (const auto preset = environmentPath("AZURERENDER_EDITOR_WORKSPACE"))
            session_->edit("workspace.preset", {{"id", preset->u8string()}});
    if(!workspace_.diagnostic.empty()) session_->log(workspace_.diagnostic);
}

}
#endif
