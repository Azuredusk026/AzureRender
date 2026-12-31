#include "editor/plugins/EditorPlugins.hpp"
#include "runtime/GameRuntime.hpp"
#include "editor/plugins/EditorPreview.hpp"
#include "ui/localization/Localization.hpp"
#include "editor/ImGuiEditorLayer.hpp"
#include "editor/workbench/RenderTelemetry.hpp"
#include "platform/HostFrontend.hpp"
#include "ui/Widgets.hpp"
#include "editor/ui/ObjectCreationMenu.hpp"
#include "editor/GameplayDebugGeometry.hpp"
#include "runtime/InputPreferences.hpp"
#include "render/RenderMath.hpp"
#include "render/CameraProjection.hpp"
#include "reflection/Registry.hpp"
#include "ecs/Components.hpp"
#include <GLFW/glfw3.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string_view>
#ifdef AZURERENDER_HAS_IMGUI
#include <imgui.h>
#include "editor/shell/EditorActions.hpp"
namespace azurerender {
namespace {
struct ViewChoice {
    const char* value;
    const char* label;
};
constexpr ViewChoice projections[]{{"perspective", "透视"}, {"orthographic", "正交"}};
constexpr ViewChoice overlayPolicies[]{{"hidden", "隐藏"}, {"selected", "仅选中对象"}, {"all", "全部"}};
constexpr ViewChoice gizmoSpaces[]{{"world", "世界坐标"}, {"local", "局部坐标"}};
constexpr ViewChoice gizmoPivots[]{{"active", "活动对象原点"}, {"bounds", "选区包围盒中心"}};

std::array<float, 4> renderStatus(const FrameRenderTelemetry& frame, bool frozen,
                                  ImVec2 origin, ImVec2 size, float scale) {
    const auto timing = [](float value) {
        if (value < 0) return std::string("--");
        char text[32];
        std::snprintf(text, sizeof(text), "%.2f", value);
        return std::string(text);
    };
    char scene[512], timingText[160];
    std::snprintf(scene, sizeof(scene), "%s%s%u x %u  |  Vulkan  |  %s / %s",
        frozen ? ui::tr("Frozen") : "", frozen ? "  |  " : "",
        frame.width, frame.height, frame.pipeline.c_str(), frame.path.c_str());
    std::snprintf(timingText, sizeof(timingText), ui::tr("FOV %.1f°  |  GPU %s ms  |  Local %s ms"),
        frame.fovDegrees, timing(frame.frameMs).c_str(), timing(frame.localMs).c_str());
    std::string text = std::string(scene) + "  |  " + timingText;
    const auto margin = 9.F * scale, pad = 7.F * scale;
    const float available = size.x - 2 * (margin + pad) - 85.F * scale;
    if (ImGui::CalcTextSize(text.c_str()).x > available) text = std::string(scene) + "\n" + timingText;
    const auto measured = ImGui::CalcTextSize(text.c_str());
    const ImVec2 top{origin.x + margin, origin.y + margin};
    const ImVec2 end{top.x + std::min(measured.x, std::max(1.F, available)) + 2 * pad,
                     top.y + measured.y + 1.5F * pad};
    if (available < 80.F * scale || end.y > origin.y + size.y) return {};
    const auto theme = ui::ThemeTokens::dark();
    auto backdrop = theme.recessed;
    backdrop.w = .9F;
    auto* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(top, end, true);
    draw->AddRectFilled(top, end, ImGui::ColorConvertFloat4ToU32(backdrop), 4 * scale);
    draw->AddRectFilled(top, {top.x + 2 * scale, end.y},
                        ImGui::ColorConvertFloat4ToU32(frozen ? theme.warning : theme.accent));
    draw->AddText({top.x + pad, top.y + .75F * pad}, ImGui::ColorConvertFloat4ToU32(theme.text), text.c_str());
    draw->PopClipRect();
    return {top.x, top.y, end.x - top.x, end.y - top.y};
}
} // namespace
#ifndef IMGUI_HAS_DOCK
namespace {
void setFallbackPanelRect(float x,float y,float width,float height){
    const auto display=ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos({display.x*x,display.y*y},ImGuiCond_Always);
    ImGui::SetNextWindowSize({display.x*width,display.y*height},ImGuiCond_Always);
}
}
#endif
void ImGuiEditorLayer::drawViewportPanel(PanelContext&) {
#ifndef IMGUI_HAS_DOCK
    setFallbackPanelRect(0.20F, 0.0F, 0.56F, 0.72F);
#endif
    const auto metrics=ui::UiMetrics::fromScale(dpi_);
    const bool compact=EditorWorkspace::layout(ImGui::GetIO().DisplaySize.x,ImGui::GetIO().DisplaySize.y,dpi_,session_->settings().get("editor.compact").get<bool>()).compact;
    if(compact){ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{metrics.padding,0});ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{metrics.spacing * 0.5F,metrics.axisSpacing});}
    if(!ImGui::Begin(session_->editCameraActive()?ui::tr("场景###viewport"):ui::tr("游戏###viewport"),workspace_.open("viewport"))){cancelViewportGizmo();navigationButton_=-1;setNavigationCapture(false);ImGui::End();if(compact)ImGui::PopStyleVar(2);return;}
    // Dock titles use the shared padding; compact controls only affect panel contents.
    if(compact)ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,{metrics.padding,0});
    const auto* graph = workspace_.visible("render-graph") ? &session_->renderTelemetry() : nullptr;
    const bool presentation = session_->projectCleanViewport(graph && graph->state().clean);
    if(!presentation && (!compact||session_->documents().describe(context_->documentId(),false).size()>1))drawDocumentTabs();
    // A sampled canvas owns its framing. Return to 3D tools at the level pose
    // or when the workbench explicitly bypasses the layer stack.
    auto* layered = session_->plugins().service<ILayeredViewSource>();
    const bool sampling = !session_->playing() && context_->isProject() &&
        layered && layered->sample().frame &&
        session_->workbenchPresets().layeredView().value_or(context_->renderSettings().layered.view) != 6;
    const bool sceneTools = session_->editCameraActive() && !sampling;
    const bool play = !session_->editCameraActive();
    const bool canvas = play && gameUi_ && gameUi_->layers() && context_->renderSettings().layered.view != 6;
    const bool focusInToolbar = canvas && session_->game() && !session_->game()->hasCamera() &&
        glfwGetInputMode(frontend_->nativeHandle(), GLFW_CURSOR) != GLFW_CURSOR_DISABLED;
    if (sampling && viewportGizmoDragActive_) cancelViewportGizmo();
    viewportFocused_ = ImGui::IsWindowFocused(
        ImGuiFocusedFlags_RootAndChildWindows);
    bool gameUiTyping=false;
    if (!viewportTextures_.empty()) {
        if(!presentation) {
            ImGui::BeginDisabled(session_->playing()||session_->building()||sampling);
            struct ToolButton {const char* id;const char* label;const char* binding;EditorContext::GizmoMode mode;};
            const ToolButton tools[]={
                {"Hand","选择","editor.shortcuts.select",EditorContext::GizmoMode::Select},
                {"Move","移动","editor.shortcuts.move",EditorContext::GizmoMode::Translate},
                {"Rotate","旋转","editor.shortcuts.rotate",EditorContext::GizmoMode::Rotate},
                {"Scale","缩放","editor.shortcuts.scale",EditorContext::GizmoMode::Scale},
            };
            for(const auto& tool:tools) {
                const auto shortcut=session_->settings().get(tool.binding).get<std::string>();
                const auto* label=ui::tr(tool.label);
                const auto tooltip=std::string(label)+" ("+shortcut+")";
                const auto buttonLabel=(compact?shortcut:std::string(label))+"###viewport-tool-"+tool.id;
                if(ui::button(buttonLabel.c_str(),{ui::ButtonVariant::Toolbar,context_->gizmoMode()==tool.mode,false,tooltip})){
                    session_->edit("viewport.gizmo-mode",{{"value",static_cast<unsigned>(tool.mode)}});
                }
                ui::disabledHint(session_->playing() || session_->building() || sampling,
                    ui::tr(sampling ? "请先结束采样。" : "请先停止预览或等待发布结束。"));
                observeWidget(std::string("mode.")+tool.id);ImGui::SameLine();
            }
            ImGui::EndDisabled();ui::nextToolbarItem(ui::buttonWidth(ui::tr("聚焦选择")));
            if(ui::button(ui::tr("聚焦选择"),{ui::ButtonVariant::Toolbar,false,context_->selectedNodes().empty(),context_->selectedNodes().empty()?ui::tr("请先选择对象。"):""})) {
                session_->edit("viewport.frame-selection");
            }observeWidget("focus");ui::nextToolbarItem(ui::buttonWidth(ui::tr("正交")));
            if(ui::button(session_->viewportView().projection==CameraProjectionKind::Orthographic?ui::tr("正交"):ui::tr("透视"),{ui::ButtonVariant::Toolbar,session_->viewportView().projection==CameraProjectionKind::Orthographic}))ImGui::OpenPopup(ui::tr("Viewport view options"));observeWidget("viewport.view-options");ui::nextToolbarItem(ui::buttonWidth(ui::tr("变换选项")));
            if(ImGui::BeginPopup(ui::tr("Viewport view options"))){
                const bool locked = !session_->editCameraActive() || session_->building() || session_->gizmo().active();
                const auto explainCamera = [&] { ui::disabledHint(locked, ui::tr("请先结束变换、预览或发布。")); };
                ImGui::BeginDisabled(locked);
                for(const auto* axis:{"+X","-X","+Y","-Y","+Z","-Z"}){if(ImGui::MenuItem(axis))session_->edit("viewport.orientation",{{"axis",axis}});explainCamera();observeWidget(std::string("viewport.orientation.")+axis);}
                ImGui::Separator();
                const bool orthographic = session_->viewportView().projection == CameraProjectionKind::Orthographic;
                for (const auto& [kind, label] : projections) {
                    if (ImGui::MenuItem(ui::tr(label), nullptr, orthographic == (std::string_view(kind) == "orthographic")))
                        session_->edit("viewport.projection", {{"value", kind}});
                    explainCamera();
                    observeWidget(std::string("viewport.projection.") + kind);
                }
                ImGui::Separator();
                const auto& policies = session_->viewportOverlayPolicies();
                for (const auto& provider : session_->viewportOverlays().describe()) {
                    const auto& category = provider.at("category").get_ref<const std::string&>();
                    const auto& title = provider.at("label").get_ref<const std::string&>();
                    if (ImGui::BeginMenu(ui::tr(title.c_str()))) {
                        const auto found = policies.find(category);
                        const std::string current = found == policies.end() ? "hidden" : found->second;
                        for (const auto& [policy, label] : overlayPolicies) {
                            if (ImGui::MenuItem(ui::tr(label), nullptr, current == policy))
                                session_->edit("viewport.overlay-policy", {{"category", category}, {"policy", policy}});
                            observeWidget("viewport.overlay." + category + "." + policy);
                        }
                        ImGui::EndMenu();
                    }
                    explainCamera();
                    observeWidget("viewport.overlay." + category);
                }
                ImGui::EndDisabled();ImGui::EndPopup();
            }
            if(ui::button(ui::tr("变换选项"),{ui::ButtonVariant::Toolbar}))ImGui::OpenPopup(ui::tr("Transform options"));observeWidget("gizmo.options");
            if(ImGui::BeginPopup(ui::tr("Transform options"))) {
                const auto explainGizmo = [&] {
                    ui::disabledHint(session_->gizmo().active(), ui::tr("请先结束当前变换。"));
                };
                ImGui::BeginDisabled(session_->gizmo().active());
                const bool world = context_->gizmoSpace() == EditorContext::GizmoSpace::World;
                for (const auto& [space, label] : gizmoSpaces) {
                    if (ImGui::Selectable(ui::tr(label), world == (std::string_view(space) == "world")))
                        session_->edit("viewport.gizmo-options", {{"space", space}});
                    explainGizmo();
                    observeWidget(std::string("gizmo.space.") + space);
                }
                ImGui::Separator();
                const bool active = context_->gizmoPivot() == EditorContext::GizmoPivot::Active;
                for (const auto& [pivot, label] : gizmoPivots) {
                    if (ImGui::Selectable(ui::tr(label), active == (std::string_view(pivot) == "active")))
                        session_->edit("viewport.gizmo-options", {{"pivot", pivot}});
                    explainGizmo();
                    observeWidget(std::string("gizmo.pivot.") + pivot);
                }
                bool snap=session_->settings().get("editor.gizmo.snap").get<bool>();
                if(ImGui::Checkbox(ui::tr("Snap (Ctrl)"),&snap))session_->edit("settings.set",{{"name","editor.gizmo.snap"},{"value",snap},{"source","user-file"}});observeWidget("gizmo.snap");
                explainGizmo();
                for(const auto& entry:std::vector<std::pair<const char*,const char*>>{{ui::tr("Move step"),"editor.gizmo.moveStep"},{ui::tr("Rotate degrees"),"editor.gizmo.rotateStep"},{ui::tr("Scale step"),"editor.gizmo.scaleStep"}}) {
                    float step=session_->settings().get(entry.second).get<float>();
                    if(ImGui::InputFloat(entry.first,&step))session_->edit("settings.set",{{"name",entry.second},{"value",step},{"source","user-file"}});
                    explainGizmo();
                }
                ImGui::EndDisabled();ImGui::EndPopup();
            }
            const auto& modes=session_->viewportDiagnosticModes();
            if(modes.size()>1 && (!session_->study().active() || graph || session_->viewportDiagnosticMode())){
                const auto mode=session_->viewportDiagnosticMode();
                const auto* current=mode?ui::tr(modes.at(*mode).c_str()):ui::tr("场景显示");
                const std::string label=std::string(current)+"###viewport-diagnostics";
                ui::nextToolbarItem(ui::buttonWidth(label.c_str()));
                const ui::ButtonOptions options{ui::ButtonVariant::Toolbar,mode.has_value(),
                    session_->playing()||session_->building(),ui::tr(session_->playing() || session_->building() ?
                    "请先停止预览或等待发布结束。" : "视口观察模式 (0)")};
                if(ui::button(label.c_str(),options))ImGui::OpenPopup("viewport-diagnostics");
                observeWidget("viewport.diagnostics");
                if(ImGui::BeginPopup("viewport-diagnostics")){
                    ImGui::BeginDisabled(session_->playing()||session_->building());
                    if(ImGui::MenuItem(ui::tr("使用场景显示"),nullptr,!mode)){
                        session_->edit("viewport.diagnostic-mode",{{"value",-1}});
                    }
                    observeWidget("viewport.diagnostic.default");
                    for(std::size_t i=0;i<modes.size();++i){
                        if(ImGui::MenuItem(ui::tr(modes[i].c_str()),nullptr,mode && *mode==i)){
                            session_->edit("viewport.diagnostic-mode",{{"value",i}});
                        }
                        observeWidget("viewport.diagnostic."+std::to_string(i));
                    }
                    ImGui::EndDisabled();
                    ImGui::EndPopup();
                }
            }
            if (focusInToolbar) {
                const auto* hint = ui::tr("点击游戏画面聚焦输入");
                const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
                if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + ImGui::CalcTextSize(hint).x < right) {
                    ImGui::SameLine();
                    ImGui::TextDisabled("%s", hint);
                }
            }
        }
        const ImVec2 available = ImGui::GetContentRegionAvail();
        const ImVec2 framebufferScale = ImGui::GetIO().DisplayFramebufferScale;
        const bool fixedStudy=session_->study().active() && !session_->playing();
        const std::uint32_t desiredWidth = fixedStudy ? session_->study().renderWidth() : static_cast<std::uint32_t>(
            std::max(std::floor(available.x * framebufferScale.x), 64.0F));
        const std::uint32_t desiredHeight = fixedStudy ? session_->study().renderHeight() : static_cast<std::uint32_t>(
            std::max(std::floor(available.y * framebufferScale.y), 64.0F));
        if (desiredWidth == resizeCandidateWidth_
            && desiredHeight == resizeCandidateHeight_) {
            resizeStableFrames_ = std::min(resizeStableFrames_ + 1, 60U);
        } else {
            resizeCandidateWidth_ = desiredWidth;
            resizeCandidateHeight_ = desiredHeight;
            resizeStableFrames_ = 0;
        }
        if (resizeStableFrames_ >= 4
            && (desiredWidth != viewportWidth_
                || desiredHeight != viewportHeight_)
            && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            viewportResizePending_ = true;
        }
        const float aspect = static_cast<float>(viewportWidth_)
            / static_cast<float>(viewportHeight_);
        ImVec2 imageSize{available.x, available.x / aspect};
        if (imageSize.y > available.y) {
            imageSize.y = available.y;
            imageSize.x = available.y * aspect;
        }
        const ImVec2 cursor = ImGui::GetCursorPos();
        ImGui::SetCursorPos({
            cursor.x + std::max((available.x - imageSize.x) * 0.5F, 0.0F),
            cursor.y + std::max((available.y - imageSize.y) * 0.5F, 0.0F),
        });
        ImGui::Image(
            reinterpret_cast<ImTextureID>(
                viewportTextures_[viewportImageIndex_]),
            imageSize);
        if(!session_->playing() && !session_->building() && ImGui::BeginDragDropTarget()){
            if(const auto* payload=ImGui::AcceptDragDropPayload("AZURE_RESOURCE")){
                const auto minimum=ImGui::GetItemRectMin();const auto mouse=ImGui::GetMousePos();
                const auto ray=cameraPickRay(session_->viewportView(),(mouse.x-minimum.x)/imageSize.x,(mouse.y-minimum.y)/imageSize.y,imageSize.x/imageSize.y);
                session_->edit("asset.place",{{"asset",static_cast<const char*>(payload->Data)},{"origin",ray.origin},{"direction",ray.direction}});
            }
            ImGui::EndDragDropTarget();
        }
        // Draw the viewport gizmo handles (if any selected primitive has a
        // valid screen projection). We compute endpoints here so the click
        // and drag logic can hit-test against them.
        const ImVec2 itemMin = ImGui::GetItemRectMin();
        imageRect_={itemMin.x,itemMin.y,imageSize.x,imageSize.y};
        if (sceneResourcesPending_) {
            const auto* text=ui::tr("正在准备场景资源");
            const ImVec2 origin{itemMin.x+12.F,itemMin.y+12.F};
            const auto size=ImGui::CalcTextSize(text);
            auto* draw=ImGui::GetWindowDrawList();
            draw->AddRectFilled(origin,{origin.x+size.x+16.F,origin.y+size.y+12.F},IM_COL32(22,24,30,220),4.F);
            draw->AddText({origin.x+8.F,origin.y+6.F},IM_COL32(240,241,243,255),text);
        }
        widgets_["viewport.image"]=imageRect_;
        for(auto item=widgets_.begin();item!=widgets_.end();)if(item.key().rfind("pick.",0)==0)item=widgets_.erase(item);else ++item;
        if(context_->isProject()) {
            for(const auto& target:context_->pickTargets()) {
                const auto projected=context_->projectDebugPoint(target.second);
                if(projected)widgets_["pick."+target.first]={itemMin.x+(*projected)[0]*imageSize.x-1,itemMin.y+(*projected)[1]*imageSize.y-1,2,2};
            }
        }
        if(session_->debugOverlay){
            auto* draw=ImGui::GetWindowDrawList();draw->PushClipRect(itemMin,{itemMin.x+imageSize.x,itemMin.y+imageSize.y},true);
            auto line=[&](const DebugLine& edge,ImU32 color){auto a=context_->projectDebugPoint(edge.from),b=context_->projectDebugPoint(edge.to);
                if(a&&b){draw->AddLine({itemMin.x+(*a)[0]*imageSize.x,itemMin.y+(*a)[1]*imageSize.y},{itemMin.x+(*b)[0]*imageSize.x,itemMin.y+(*b)[1]*imageSize.y},color,1.5F);++debugLineCount_;}};
            const auto scene=session_->viewScene();auto* runtime=session_->runtime();const auto registry=reflection::makeRuntimeRegistry();
            for(const auto& node:scene.nodes){
                ecs::TransformComponent transform{node.translation,node.rotation,node.scale};
                game::RigidBody body;game::Character character;bool hasBody=false,hasCharacter=false;
                if(runtime){const auto entity=runtime->entity(node.id);if(const auto* value=runtime->world().tryGet<game::RigidBody>(entity)){body=*value;hasBody=true;}if(const auto* value=runtime->world().tryGet<game::Character>(entity)){character=*value;hasCharacter=true;}}
                else{auto data=context_->componentData(node.id,"azure.rigid-body");if(!data.is_null()){registry.decode("azure.rigid-body",&body,{{"type","azure.rigid-body"},{"version",1},{"data",data}});hasBody=true;}
                    data=context_->componentData(node.id,"azure.character");if(!data.is_null()){registry.decode("azure.character",&character,{{"type","azure.character"},{"version",registry.type("azure.character").version},{"data",data}});hasCharacter=true;}}
                if(hasBody)for(const auto& edge:debugRigidBody(transform,body))line(edge,body.trigger?IM_COL32(255,210,60,220):IM_COL32(70,220,120,220));
                if(hasCharacter)for(const auto& edge:debugCapsule(transform,character))line(edge,IM_COL32(80,180,255,230));
            }
            if(auto* game=session_->game();game && game->hasCamera())line({game->camera().target(),game->camera().position()},IM_COL32(255,80,170,255));
            draw->PopClipRect();
        }
        const bool hovered=ImGui::IsItemHovered();
        const EditorPanelUi panelUi{dpi_, [this](const auto& id) { observeWidget(id); },
            [this](const auto& id, const auto& rect) { observeWidget(id, rect); }};
        session_->viewportOverlays().drawCanvas({panelUi, imageRect_, viewportWidth_, viewportHeight_,
                                                 gameUi_, hovered, sampling});
        const bool viewportPointer = hovered && imageSize.x > 0 && imageSize.y > 0
            && glfwGetInputMode(frontend_->nativeHandle(), GLFW_CURSOR) != GLFW_CURSOR_DISABLED;
        const auto& io = ImGui::GetIO();
        bool gameUiPointer=false;
        bool gameUiWheel=false;
        if(session_->playing() && gameUi_ && imageSize.x>0 && imageSize.y>0){
            if (viewportPointer) {
                const auto mouse = ImGui::GetMousePos();
                const auto x = static_cast<int>((mouse.x-itemMin.x)*viewportWidth_/imageSize.x);
                const auto y = static_cast<int>((mouse.y-itemMin.y)*viewportHeight_/imageSize.y);
                gameUiPointer = gameUi_->pointer(x, y, ImGui::IsMouseDown(ImGuiMouseButton_Left));
                if (play) gameUiWheel = gameUi_->wheel(x, y, io.MouseWheelH, io.MouseWheel);
            }else gameUi_->pointer(-1,-1,false);
            gameUiTyping=play&&gameUi_->wantsKeyboard();
            if(viewportFocused_){for(auto character:io.InputQueueCharacters)gameUi_->character(character);}
        }
        if (play && viewportPointer && viewportFocused_ && !gameUiTyping && !gameUiWheel
            && !io.WantTextInput && !io.AppFocusLost && io.MouseWheel != 0) {
            if (auto* game = session_->game()) game->cameraInput(0, 0, io.MouseWheel);
        }
        if(play && hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)){
            ImGui::SetWindowFocus();
            viewportFocused_=true;
            gameCaptureRequested_=!gameUiPointer&&!gameUiTyping;
        }
        if(play && !canvas && session_->game()){
            const auto selected=session_->game()->renderCamera();
            if(!selected.view){
                auto* draw=ImGui::GetWindowDrawList();
                draw->AddText({itemMin.x+12,itemMin.y+12},IM_COL32(255,205,105,255),ui::tr("未找到启用的游戏相机，正在使用默认视角"));
            }
        }
        if(!presentation && sceneTools)drawViewportOverlays(itemMin,imageSize);
        const bool orientationOver=!presentation&&sceneTools&&drawViewportOrientation(itemMin,imageSize);
        const bool gizmoOver=orientationOver||(!presentation&&sceneTools&&drawViewportGizmo(itemMin,imageSize));
        if (graph && graph->state().hud && graph->latest() && !sceneResourcesPending_) {
            const auto rect = renderStatus(*graph->latest(), graph->state().frozen, itemMin, imageSize, dpi_);
            if (rect[2] > 0) observeWidget("viewport.hud", rect);
        }
        const auto& navIo=ImGui::GetIO();
        const bool navigationAllowed=sceneTools && !session_->building() && !navIo.WantTextInput
            && !ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId|ImGuiPopupFlags_AnyPopupLevel)
            && !navIo.AppFocusLost && !viewportGizmoDragActive_;
        if(!navigationAllowed)navigationButton_=-1;
        if(navigationAllowed && hovered && !orientationOver && navigationButton_<0) {
            if(ImGui::IsMouseClicked(ImGuiMouseButton_Right))navigationButton_=ImGuiMouseButton_Right;
            else if(ImGui::IsMouseClicked(ImGuiMouseButton_Middle))navigationButton_=ImGuiMouseButton_Middle;
            else if(navIo.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left))navigationButton_=ImGuiMouseButton_Left;
            if(navigationButton_>=0){navigationUsed_=false;ImGui::SetWindowFocus();viewportFocused_=true;}
        }
        if(navigationButton_>=0&&ImGui::IsMouseDragging(navigationButton_,3*dpi_))navigationUsed_=true;
        if(navigationButton_>=0 && (!ImGui::IsMouseDown(navigationButton_) || ImGui::IsKeyPressed(ImGuiKey_Escape,false))){
            const bool contextClick=navigationButton_==ImGuiMouseButton_Right&&!navigationUsed_&&ImGui::IsMouseReleased(ImGuiMouseButton_Right);
            navigationButton_=-1;if(contextClick)ImGui::OpenPopup(ui::tr("Viewport context"));
        }
        setNavigationCapture(navigationButton_==ImGuiMouseButton_Right);
        if(ImGui::BeginPopup(ui::tr("Viewport context"))){
            const auto frameKey = session_->settings().get("editor.shortcuts.frame").get<std::string>();
            if (ImGui::MenuItem(ui::tr("聚焦选择"), frameKey.c_str(), false, !session_->selection().selected().empty()))
                session_->edit("viewport.frame-selection");
            const auto explainSelection = [&] {
                ui::disabledHint(session_->selection().selected().empty(), ui::tr("请先选择对象。"));
            };
            explainSelection();
            const bool blocked = session_->playing() || session_->building();
            const auto explainEdit = [&] {
                if (blocked) ui::disabledHint(true, ui::tr("请先停止预览或等待发布结束。"));
                else explainSelection();
            };
            ImGui::BeginDisabled(blocked);
            const bool selected = !session_->selection().selected().empty();
            if (ImGui::MenuItem(ui::tr("复制"), "Ctrl+C", false, selected))
                actions_->clipboard.copy(*session_, notifications_);
            explainEdit();
            observeWidget("viewport.copy");
            const bool paste = actions_->clipboard.hasData(*session_);
            if (ImGui::MenuItem(ui::tr("粘贴"), "Ctrl+V", false, paste))
                actions_->clipboard.paste(*session_, notifications_);
            ui::disabledHint(blocked || !paste, ui::tr(blocked ? "请先停止预览或等待发布结束。" : "请先复制当前场景中的对象。"));
            observeWidget("viewport.paste");
            if(ImGui::MenuItem(ui::tr("创建副本"),"Ctrl+D",false,selected))session_->edit("node.duplicate");
            explainEdit();
            observeWidget("viewport.duplicate");
            if(ImGui::MenuItem(ui::tr("删除"),"Delete",false,!session_->selection().selected().empty()))session_->edit("node.delete");
            explainEdit();
            observeWidget("viewport.delete");
            if(ImGui::BeginMenu(ui::tr("创建对象"))){ui::objectCreationMenu(session_->nodePresets().describe(),[&](const auto& preset){session_->edit("node.create-preset",{{"preset",preset}});});ImGui::EndMenu();}
            ui::disabledHint(blocked, ui::tr("请先停止预览或等待发布结束。"));
            ImGui::EndDisabled();ImGui::EndPopup();
        }
        if (hovered || navigationButton_>=0 || viewportGizmoDragActive_) {
            if(navigationAllowed && navigationButton_==ImGuiMouseButton_Right){
                if(io.MouseWheel!=0){
                    navigationUsed_=true;
                    const auto changed=session_->edit("viewport.fly-speed",{{"steps",io.MouseWheel}});
                    if(changed)settingsSaveRequested_=true;
                }
            }
            else if(navigationAllowed && hovered && !orientationOver)viewportInput_.zoomSteps += io.MouseWheel;
            const float sx=session_->settings().get("editor.camera.invertX").get<bool>()?-1.F:1.F;
            const float sy=session_->settings().get("editor.camera.invertY").get<bool>()?-1.F:1.F;
            const auto sensitivity=session_->settings().get("editor.camera.lookDegreesPerPixel").get<float>()*.01745329252F/.008F;
            const auto mouseDelta=navigationButton_>=0 && !ImGui::IsMouseClicked(navigationButton_)?io.MouseDelta:ImVec2{0,0};
            if(navigationButton_==ImGuiMouseButton_Right) {
                viewportInput_.lookDeltaX+=mouseDelta.x*sensitivity*sx;
                viewportInput_.lookDeltaY+=mouseDelta.y*sensitivity*sy;
                viewportInput_.flyForward=static_cast<float>(ImGui::IsKeyDown(ImGuiKey_W))-static_cast<float>(ImGui::IsKeyDown(ImGuiKey_S));
                viewportInput_.flyRight=static_cast<float>(ImGui::IsKeyDown(ImGuiKey_D))-static_cast<float>(ImGui::IsKeyDown(ImGuiKey_A));
                viewportInput_.flyUp=static_cast<float>(ImGui::IsKeyDown(ImGuiKey_E))-static_cast<float>(ImGui::IsKeyDown(ImGuiKey_Q));
                navigationUsed_ |= viewportInput_.flyForward!=0 || viewportInput_.flyRight!=0 || viewportInput_.flyUp!=0;
                viewportInput_.flySpeed=session_->settings().get("editor.camera.flySpeed").get<float>()*(io.KeyShift?session_->settings().get("editor.camera.boost").get<float>():1.F);
                viewportInput_.deltaSeconds=io.DeltaTime;
            }else if(navigationButton_==ImGuiMouseButton_Left) {
                const auto orbitSensitivity=session_->settings().get("editor.camera.orbitDegreesPerPixel").get<float>()*.01745329252F/.008F*session_->settings().get("editor.camera.orbitSensitivity").get<float>();
                viewportInput_.orbitDeltaX+=mouseDelta.x*orbitSensitivity*sx;
                viewportInput_.orbitDeltaY+=mouseDelta.y*orbitSensitivity*sy;
            }else if(navigationButton_==ImGuiMouseButton_Middle){viewportInput_.panDeltaX+=mouseDelta.x;viewportInput_.panDeltaY+=mouseDelta.y;}

            const bool pickThisClick=!gizmoOver && !viewportGizmoDragActive_;
            if (sceneTools && !session_->building() && pickThisClick
                && navigationButton_<0 && hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                const ImVec2 mousePosition = io.MousePos;
                if (imageSize.x > 0.0F && imageSize.y > 0.0F) {
                    viewportInput_.pickX = std::clamp(
                        (mousePosition.x - itemMin.x) / imageSize.x,
                        0.0F,
                        1.0F);
                    viewportInput_.pickY = std::clamp(
                        (mousePosition.y - itemMin.y) / imageSize.y,
                        0.0F,
                        1.0F);
                    viewportInput_.pickRequested = true;
                    viewportInput_.pickAdditive=io.KeyCtrl;
                }
            }

        }
    }
    if(!viewportTextures_.empty() && sceneTools && !presentation){
        auto* draw=ImGui::GetWindowDrawList();const bool flying=navigationButton_==ImGuiMouseButton_Right;
        const float speed=session_->settings().get("editor.camera.flySpeed").get<float>()*(flying&&ImGui::GetIO().KeyShift?session_->settings().get("editor.camera.boost").get<float>():1.F);
        char status[160];if(flying)std::snprintf(status,sizeof(status),ui::tr("Fly | %.2f m/s\nWASD  E/Q  Shift  Wheel speed  Esc release"),static_cast<double>(speed));
        else std::snprintf(status, sizeof(status), ui::tr("%s | 右键：移动与观察\n滚轮：缩放 | %s：聚焦"),
            session_->viewportView().projection == CameraProjectionKind::Orthographic ? ui::tr("正交") : ui::tr("透视"),
            session_->settings().get("editor.shortcuts.frame").get<std::string>().c_str());
        const auto theme=ui::ThemeTokens::dark();auto background=theme.recessed;background.w=.84F;
        const ImVec2 lower{imageRect_[0]+imageRect_[2],imageRect_[1]+imageRect_[3]},hud{imageRect_[0]+metrics.padding,lower.y-46*dpi_};
        draw->PushClipRect({imageRect_[0],imageRect_[1]},lower,true);draw->AddRectFilled({hud.x-4*dpi_,hud.y-2*dpi_},{std::min(lower.x,hud.x+330*dpi_),hud.y+42*dpi_},ImGui::ColorConvertFloat4ToU32(background),4*dpi_);draw->AddText(hud,ImGui::ColorConvertFloat4ToU32(theme.text),status);draw->PopClipRect();
    }
    if(!viewportTextures_.empty() && play && !focusInToolbar){
        const bool captured=glfwGetInputMode(frontend_->nativeHandle(),GLFW_CURSOR)==GLFW_CURSOR_DISABLED;
        auto* draw=ImGui::GetWindowDrawList();
        const ImVec2 minimum{imageRect_[0],imageRect_[1]};
        const ImVec2 maximum{minimum.x+imageRect_[2],minimum.y+imageRect_[3]};
        const auto* game=session_->game();
        const auto* hint=ui::tr(captured?"按 Esc 释放鼠标":game&&game->hasCamera()?"点击游戏画面捕获鼠标":"点击游戏画面聚焦输入");
        const auto size=ImGui::CalcTextSize(hint);
        const ImVec2 position{minimum.x+metrics.padding,maximum.y-size.y-metrics.padding};
        draw->PushClipRect(minimum,maximum,true);
        draw->AddRectFilled({position.x-4*dpi_,position.y-2*dpi_},
            {position.x+size.x+4*dpi_,position.y+size.y+2*dpi_},IM_COL32(20,25,32,215),4*dpi_);
        draw->AddText(position,IM_COL32_WHITE,hint);
        draw->PopClipRect();
    }
    if(!viewportTextures_.empty() && play){
        const auto& io=ImGui::GetIO();
        gameInputAllowed_=viewportFocused_&&!gameUiTyping&&!io.WantTextInput&&!io.AppFocusLost
            && !ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId|ImGuiPopupFlags_AnyPopupLevel);
    }
    viewportAcceptsShortcuts_ = (viewportFocused_ || navigationButton_>=0)
        && !ImGui::GetIO().WantTextInput
        && !ImGui::GetIO().AppFocusLost
        && !ImGui::IsAnyItemActive();
    if(compact)ImGui::PopStyleVar();
    ImGui::End();
    if(compact)ImGui::PopStyleVar(2);
}

}
#endif
