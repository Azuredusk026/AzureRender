#pragma once

#include "plugins/narrative/NarrativeDocument.hpp"
#include "assets/Layered2DState.hpp"
#include "editor/EditorSession.hpp"
#include "editor/workbench/WorkbenchPresetService.hpp"
#include "ui/Widgets.hpp"
#include <algorithm>

namespace azurerender {
// Both inspectors edit the document-local cursor. A comparison never writes
// a preset, changes the project or starts the player.
template<class Observe>
void drawLayeredPreviewControls(EditorSession& session, const Observe& observe) {
    const auto& sequence = narrative::sequence(session);
    const auto cursor = sequence.cursor();
    if (cursor.id.empty() || !sequence.scene() || !sequence.graph()->projection().tracks()) return;
    const auto change = [&](nlohmann::json values) {
        values["node"] = cursor.id;
        if (!values.contains("seconds")) values["seconds"] = cursor.seconds;
        session.edit("workbench.sequence.seek", values);
    };
    ImGui::PushID("layeredPreview");
    ImGui::SeparatorText("Preview in Viewport");
    bool mesh = cursor.mesh, particles = cursor.particles;
    if (ImGui::Checkbox("Mesh", &mesh)) change({{"mesh", mesh}});
    observe("layered.mesh");
    ImGui::SameLine();
    ImGui::BeginDisabled(sequence.scene()->particles.empty());
    if (ImGui::Checkbox("Particles", &particles)) change({{"particles", particles}});
    observe("layered.particles");
    ImGui::EndDisabled();
    ImGui::SetNextItemWidth(-1);
    const char* label = cursor.mode.empty() ? "Transition / authored" : cursor.mode.c_str();
    if (ImGui::BeginCombo("##transition", label)) {
        const auto option = [&](const char* title, const char* mode, bool disabled = false) {
            ImGui::BeginDisabled(disabled);
            if (ImGui::Selectable(title, cursor.mode == mode)) change({{"mode", mode}});
            observe(std::string("layered.transition.") + (*mode ? mode : "authored"));
            ImGui::EndDisabled();
        };
        option("Transition / authored", "");
        option("Bypass screen transition", "off");
        option("Cross dissolve", "dissolve");
        option("Rule texture wipe", "wipe", sequence.scene()->rules.empty());
        option("Fade to black", "black");
        option("White flash", "white");
        option("Chromatic shift", "chromatic");
        option("Soft blur", "blur");
        ImGui::EndCombo();
    }
    observe("layered.transition");
    ImGui::SetNextItemWidth(-1);
    const std::string origin = "From / " + (cursor.origin.empty() ? std::string("outline") : cursor.origin);
    if (ImGui::BeginCombo("##from", origin.c_str())) {
        if (ImGui::Selectable("Previous in outline", cursor.origin.empty())) change({{"origin", ""}, {"originTime", -1}});
        for (const auto& node : sequence.nodes())
            if (ImGui::Selectable(node.id.c_str(), cursor.origin == node.id))
                change({{"origin", node.id}, {"originTime", -1}});
        ImGui::EndCombo();
    }
    observe("layered.origin");
    if (cursor.mode == "wipe" && !sequence.scene()->rules.empty()) {
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##rule", cursor.rule.empty() ? "Rule / default" : cursor.rule.c_str())) {
            for (const auto& rule : sequence.scene()->rules)
                if (ImGui::Selectable(rule.c_str(), cursor.rule == rule)) change({{"rule", rule}});
            ImGui::EndCombo();
        }
        observe("layered.rule");
    }
    const auto& frame = sequence.frame();
    if (frame && frame->transition) {
        const auto& fx = *frame->transition;
        const auto mode = Layered2DTransition::names.at(static_cast<unsigned>(fx.mode));
        ImGui::TextDisabled("%s  %.1f%%  /  %.2f", mode.data(), fx.progress * 100.F, fx.amount);
    }
    ImGui::PopID();
}
} // namespace azurerender
