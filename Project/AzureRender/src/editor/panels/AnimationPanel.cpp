#include "ui/localization/Localization.hpp"
#include "editor/ImGuiEditorLayer.hpp"
#include "editor/animation/AnimationOperations.hpp"
#include "ui/Containers.hpp"
#include "ui/UiScopes.hpp"
#include "ui/Widgets.hpp"
#ifdef AZURERENDER_HAS_IMGUI
#include <algorithm>
#include <array>
#include <cstdio>
#include <imgui.h>

namespace azurerender {

void ImGuiEditorLayer::drawAnimationPanel(PanelContext& panelContext) {
    const auto& view = panelContext.view();
    ImGui::SetNextWindowSize({360 * dpi_, 480 * dpi_}, ImGuiCond_FirstUseEver);
    const auto* title = workspace_.presetId() == "workbench" ? ui::tr("动画###animation") : ui::tr("动画预览###animation");
    ui::WindowScope window(title, workspace_.open("animation"));
    if (!window) return;
    if (!view.selectedNode() || view.selectedNode()->resourceId.empty()) {
        ui::emptyState(ui::tr("Select a model"), ui::tr("Choose a model in the hierarchy to inspect its clips and morph targets."));
        return;
    }
    const auto node = view.selectedNode()->id;
    try {
        const auto preview = inspectAnimation(*session_, node);
        const auto animated = !preview.clips.empty();
        if (!animated && preview.targets.empty()) {
            ui::emptyState(ui::tr("No clips or morph targets"), ui::tr("Select a model with animation or blend shapes."));
            return;
        }
        ui::ScopedId scope(node.c_str());
        ui::ScopedDisabled disabled(session_->playing() || session_->building() || view.importing(), ui::tr("请等待导入结束。"));
        const auto endEdit = [&] {
            if (ImGui::IsItemActive() && ImGui::IsKeyPressed(ImGuiKey_Escape, false))
                session_->edit("history.cancel-edit");
            else if (ImGui::IsItemDeactivatedAfterEdit())
                session_->edit("history.end-edit");
        };
        const auto button = [&](const char* label, const char* id, const char* hint = "", bool primary = false) {
            ui::ButtonOptions options;
            options.tooltip = hint;
            if (primary) options.variant = ui::ButtonVariant::Primary;
            const bool clicked = ui::button(label, options);
            observeWidget(id);
            return clicked;
        };
        const auto seek = [&](double time, double fade, bool drag) {
            session_->edit("animation.seek", {{"node", node}, {"state", preview.state}, {"time", time},
                                             {"previous", preview.previous}, {"crossfade", fade}},
                           drag ? "animation.seek." + node : std::string());
        };

        const auto drawClip = [&] {
            if (animated) {
                if (button(preview.playing ? ui::tr("Pause") : ui::tr("Play"), "animation.play-pause", ui::tr("Play or pause this clip"), true))
                    session_->edit(preview.playing ? "animation.pause" : "animation.play", {{"node", node}});
                ui::nextToolbarItem(ui::buttonWidth(ui::tr("Preview Pose")));
                if (button(ui::tr("Preview Pose"), "animation.seek")) seek(preview.time, preview.crossfade, false);
                ui::nextToolbarItem(ui::buttonWidth(ui::tr("Clear")));
            }
            if (button(ui::tr("Clear"), "animation.clear", ui::tr("Release this preview and restore the scene pose")))
                session_->edit("animation.clear", {{"node", node}});

            if (animated) {
                ImGui::SetNextItemWidth(-1);
                if (ImGui::BeginCombo("##state", preview.state.c_str())) {
                    for (const auto& clip : preview.clips) {
                        if (ImGui::Selectable(clip.name.c_str(), clip.name == preview.state))
                            session_->edit("animation.seek", {{"node", node}, {"state", clip.name}, {"time", 0},
                                                              {"previous", preview.state}, {"crossfade", preview.crossfade}});
                        observeWidget("animation.state." + std::to_string(clip.index));
                    }
                    ImGui::EndCombo();
                }
                observeWidget("animation.state");
            }
        };
        const auto drawFrameStep = [&] {
            ImGui::SeparatorText(ui::tr("Frame Step"));
            ImGui::Text(ui::tr("Frame %u / %u"), preview.frame, preview.total);
            const auto fpsWidth = ImGui::CalcTextSize("60 FPS").x + ImGui::GetFrameHeight() +
                                  ImGui::GetStyle().FramePadding.x * 3;
            ui::nextToolbarItem(fpsWidth);
            ImGui::SetNextItemWidth(fpsWidth);
            const auto label = std::to_string(preview.fps) + " FPS";
            if (ImGui::BeginCombo("##fps", label.c_str())) {
                for (const unsigned fps : {24U, 30U, 60U}) {
                    const auto option = std::to_string(fps) + " FPS";
                    if (ImGui::Selectable(option.c_str(), fps == preview.fps))
                        session_->edit("animation.fps", {{"node", node}, {"fps", fps}});
                    observeWidget("animation.fps." + std::to_string(fps));
                }
                ImGui::EndCombo();
            }
            observeWidget("animation.fps");

            const auto wide = ImGui::GetContentRegionAvail().x >=
                ui::buttonWidth(ui::tr("Reset (0)")) + ui::buttonWidth(ui::tr("Back (-1f)")) + ui::buttonWidth(ui::tr("Next (+1f)")) +
                ImGui::GetStyle().ItemSpacing.x * 2;
            if (button(wide ? ui::tr("Reset (0)") : ui::tr("Reset"), "animation.reset", ui::tr("Reset to Start (0)")))
                session_->edit("animation.reset", {{"node", node}});
            ui::nextToolbarItem(ui::buttonWidth(wide ? ui::tr("Back (-1f)") : "-1f"));
            if (button(wide ? ui::tr("Back (-1f)") : "-1f", "animation.step-back", ui::tr("Step Back (-1f)")))
                session_->edit("animation.step", {{"node", node}, {"frames", -1}});
            ui::nextToolbarItem(ui::buttonWidth(wide ? ui::tr("Next (+1f)") : "+1f"));
            if (button(wide ? ui::tr("Next (+1f)") : "+1f", "animation.step-forward", ui::tr("Step Forward (+1f)")))
                session_->edit("animation.step", {{"node", node}, {"frames", 1}});
            float time = static_cast<float>(preview.time);
            ImGui::SetNextItemWidth(-1);
            if (ImGui::SliderFloat("##timeline", &time, 0, static_cast<float>(preview.duration), ui::tr("Time  %.4f s"),
                                   ImGuiSliderFlags_AlwaysClamp))
                seek(time, preview.crossfade, true);
            observeWidget("animation.time");
            endEdit();
        };
        const auto drawPlayback = [&] {
            ImGui::SeparatorText(ui::tr("Playback"));
            float speed = static_cast<float>(preview.speed);
            ImGui::SetNextItemWidth(-1);
            if (ImGui::SliderFloat("##speed", &speed, .05F, 4.F, ui::tr("Speed  %.2fx"), ImGuiSliderFlags_AlwaysClamp))
                session_->edit("animation.configure", {{"node", node}, {"speed", speed}, {"loop", preview.loop}},
                               "animation.speed." + node);
            observeWidget("animation.speed");
            endEdit();
            float fade = static_cast<float>(preview.crossfade);
            ImGui::SetNextItemWidth(-1);
            if (ImGui::SliderFloat("##fade", &fade, 0, 2, ui::tr("Crossfade  %.2f s"), ImGuiSliderFlags_AlwaysClamp))
                seek(preview.time, fade, true);
            observeWidget("animation.crossfade");
            endEdit();
            bool loop = preview.loop;
            if (ImGui::Checkbox(ui::tr("Loop"), &loop))
                session_->edit("animation.configure", {{"node", node}, {"speed", speed}, {"loop", loop}});
            observeWidget("animation.loop");
            ui::nextToolbarItem(ImGui::CalcTextSize(ui::tr("Skeleton")).x + ImGui::GetFrameHeightWithSpacing());
            const auto& policies = session_->viewportOverlayPolicies();
            bool skeleton = policies.count("skeleton") && policies.at("skeleton") == "selected";
            if (ImGui::Checkbox(ui::tr("Skeleton"), &skeleton))
                session_->edit("viewport.overlay-policy", {{"category", "skeleton"}, {"policy", skeleton ? "selected" : "hidden"}});
            observeWidget("animation.skeleton");
        };
        const auto drawMorphs = [&] {
            ImGui::SeparatorText(ui::tr("Morph Targets"));
            const auto form = session_->animations().form();
            ImGuiTextFilter filter(form.search.c_str());
            if (ui::searchField("##morph-search", ui::tr("Search morph targets"), filter))
                session_->edit("animation.morph.search", {{"query", filter.InputBuf}}, "animation.morph.search");
            observeWidget("animation.morph.search");
            endEdit();
            if (button(ui::tr("Reset All Morphs"), "animation.morph.reset", ui::tr("Set all morph weights to zero")))
                session_->edit("animation.morph.reset", {{"node", node}});
            ui::nextToolbarItem(ImGui::CalcTextSize(ui::tr("64 targets")).x);
            ImGui::TextDisabled(ui::tr("%zu targets"), preview.targets.size());
            const auto sliders = [&] {
                bool matched = false;
                for (std::size_t i = 0; i < preview.targets.size(); ++i) {
                    const auto& target = preview.targets[i];
                    if (!filter.PassFilter(target.name.c_str())) continue;
                    matched = true;
                    ui::ScopedId targetScope(static_cast<int>(i));
                    if (preview.targets.front().owner == preview.targets.back().owner)
                        ImGui::TextWrapped("%s", target.name.c_str());
                    else ImGui::TextWrapped(ui::tr("Node %u  /  %s"), target.owner, target.name.c_str());
                    float value = target.weight;
                    const auto id = "animation.morph." + std::to_string(i);
                    ImGui::SetNextItemWidth(-1);
                    if (ImGui::SliderFloat("##weight", &value, 0, 1, "%.3f", ImGuiSliderFlags_AlwaysClamp))
                        session_->edit("animation.morph.preview", {{"node", node}, {"index", i}, {"weight", value}},
                                       id + "." + node);
                    observeWidget(id);
                    endEdit();
                }
                if (!matched) ImGui::TextDisabled(ui::tr("No matching targets"));
            };
            if (preview.targets.size() <= 4) sliders();
            else {
                ui::ChildScope list("##targets", {0, ImGui::GetFrameHeightWithSpacing() * 7});
                if (list) sliders();
            }
        };
        const auto drawExpression = [&] {
            const auto& form = session_->animations().form();
            const auto pose = session_->animations().previewPose(node);
            ImGui::SeparatorText(ui::tr("Expression Pose"));
            std::array<char, 41> name{};
            std::snprintf(name.data(), name.size(), "%s", form.name.c_str());
            ImGui::SetNextItemWidth(-1);
            if (ImGui::InputTextWithHint("##pose-name", ui::tr("Pose name"), name.data(), name.size()))
                session_->edit("animation.expression.name", {{"name", name.data()}}, "animation.expression.name");
            observeWidget("animation.expression.name");
            endEdit();
            const auto validName = name.front() && std::string_view(name.data()).find_first_not_of(
                "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") == std::string_view::npos;
            const auto* nameHint = ui::tr("表情名称可用英文字母、数字、连字符和下划线，最多 40 个字符。");
            if (!validName) ui::statusText(nameHint, ui::StatusKind::Warning);
            ImGui::BeginDisabled(!validName);
            if (button(ui::tr("Preview Expression"), "animation.expression.preview",
                       ui::tr("Read a saved pose from config without changing the level")))
                session_->edit("animation.expression.preview", {{"node", node}, {"name", name.data()}});
            ImGui::EndDisabled();
            if (pose) {
                ui::nextToolbarItem(ui::buttonWidth(ui::tr("Stop Preview")));
                if (button(ui::tr("Stop Preview"), "animation.expression.stop"))
                    session_->edit("animation.expression.preview", {{"node", node}});
                ui::statusText((std::string(ui::tr("正在预览")) + " " + pose->id).c_str(), ui::StatusKind::Info);
            }
            ImGui::BeginDisabled(!validName);
            if (!preview.targets.empty() && button(ui::tr("Save Expression Pose"), "animation.expression.save",
                                                   ui::tr("Create a new ExpressionPose JSON file in the project config folder")))
                session_->edit("animation.expression.save", {{"node", node}, {"name", name.data()}});
            ImGui::EndDisabled();
            if (!form.exported.empty()) ui::statusText((std::string(ui::tr("已保存")) + " " + form.exported).c_str(), ui::StatusKind::Info);
        };
        const auto drawAnimator = [&] {
            ImGui::SeparatorText(ui::tr("Level Animator"));
            if (button(ui::tr("Set Initial State"), "animation.initial-state", ui::tr("Change the animator in the level document")))
                session_->edit("component.field", {{"type", "azure.animator"}, {"field", "state"}, {"value", preview.state}});
            const auto data = view.componentData(node, "azure.animator");
            const auto expression = data.value("expression", std::string());
            if (!expression.empty()) {
                const auto pose = nlohmann::json::parse(expression);
                if (!pose.contains("id")) return;
                ImGui::TextWrapped("%s", pose.at("id").get<std::string>().c_str());
                float weight = data.value("expressionWeight", 1.F);
                ImGui::SetNextItemWidth(-1);
                if (ImGui::SliderFloat("##expression", &weight, 0, 1, ui::tr("Weight  %.3f"), ImGuiSliderFlags_AlwaysClamp))
                    session_->edit("animation.expression.weight", {{"weight", weight}}, "animation.expression." + node);
                observeWidget("animation.expression.weight");
                endEdit();
                if (button(ui::tr("Clear Expression"), "animation.expression.clear"))
                    session_->edit("animation.expression.clear");
            }
        };

        // Keep the playback controls above the fold in a wide bottom dock.
        const auto flags = ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoSavedSettings |
                           ImGuiTableFlags_BordersInnerV;
        if (animated && ImGui::GetContentRegionAvail().x >= 900.F * dpi_ &&
            ImGui::BeginTable("##animation-sections", 3, flags)) {
            struct EndTableOnExit {
                ~EndTableOnExit() { ImGui::EndTable(); }
            } table;
            ImGui::TableNextColumn();
            ImGui::SeparatorText(ui::tr("Clip"));
            drawClip();
            ImGui::TableNextColumn();
            drawFrameStep();
            ImGui::TableNextColumn();
            drawPlayback();
            if (!preview.targets.empty()) {
                ImGui::TableNextColumn();
                drawMorphs();
            }
            ImGui::TableNextColumn();
            drawExpression();
            if (preview.configured) {
                ImGui::TableNextColumn();
                drawAnimator();
            }
        } else {
            drawClip();
            if (animated) drawFrameStep();
            if (!preview.targets.empty()) drawMorphs();
            drawExpression();
            if (animated) drawPlayback();
            if (animated && preview.configured) drawAnimator();
        }
    } catch (const std::exception& error) {
        ui::resultMessage(error.what(), true);
    }
}

}  // namespace azurerender
#endif
