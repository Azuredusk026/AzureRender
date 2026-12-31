#include "ui/localization/Localization.hpp"
#include "editor/ImGuiEditorLayer.hpp"
#include "ui/Widgets.hpp"
#include "ui/FileName.hpp"
#include "ui/UiScopes.hpp"
#include "reflection/Registry.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#ifdef AZURERENDER_HAS_IMGUI
#include <imgui.h>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
namespace azurerender {
#ifndef IMGUI_HAS_DOCK
namespace {
void setFallbackPanelRect(float x,float y,float width,float height) {
    const auto display=ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos({display.x*x,display.y*y},ImGuiCond_Always);
    ImGui::SetNextWindowSize({display.x*width,display.y*height},ImGuiCond_Always);
}
}
#endif
void ImGuiEditorLayer::drawCapturePanel(PanelContext&) {
    if(!ImGui::Begin(ui::tr("捕获###capture"),workspace_.open("capture"))){ImGui::End();return;}
    std::array<char, 128> label{};
    const std::string& current = session_->captureLabel();
    std::memcpy(label.data(), current.data(),
        std::min(current.size(), label.size() - 1));
    if (ImGui::InputText(ui::tr("标签"), label.data(), label.size())) {
        session_->setCaptureLabel(label.data());
    }
    observeWidget("capture.label");
    const bool invalid = !ui::safeFileName(session_->captureLabel() + ".png");
    if (invalid) ui::statusText(ui::tr("请使用有效的截图名称。"), ui::StatusKind::Warning);
    if (ui::button(ui::tr("捕获视口"), {ui::ButtonVariant::Default, false, invalid})) {
        notifications_.execute(*session_, EditorCommand::Capture);
    }
    observeWidget("capture.viewport");
    const auto* hint = ui::tr("PNG 与语义标签");
    ui::nextToolbarItem(ImGui::CalcTextSize(hint).x);
    ImGui::TextUnformatted(hint);
    if(session_->developerServices().image){
        if (ImGui::Checkbox(ui::tr("相机预览"), &cameraPreviewEnabled_) && !cameraPreviewEnabled_)
            session_->edit("preview.camera", {{"enabled", false}});
        observeWidget("preview.camera");
        if(cameraPreviewEnabled_ && session_->developerServices().operation){
            try {
                const auto result = session_->developerServices().operation("preview.camera", {{"enabled", true}});
                const auto handle = result.at("handle").get<std::uint64_t>();
                if(const auto texture=previewTexture(handle))
                    ImGui::Image(static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(texture)),{240*dpi_,135*dpi_});
                if (ui::button(ui::tr("捕获相机"), {ui::ButtonVariant::Default, false, invalid})) {
                    const auto result = session_->edit("preview.capture", {{"handle",handle},{"label",session_->captureLabel()}});
                    if (result) notifications_.captured(std::filesystem::u8path(result.value.at("path").get<std::string>()));
                    else notifications_.toasts.post("capture-error", session_->lastError(), ui::StatusKind::Error);
                }
                observeWidget("preview.capture");
            }catch(const std::exception& error){session_->log(error.what());}
        }
    }
    ImGui::End();
}

}
#endif
