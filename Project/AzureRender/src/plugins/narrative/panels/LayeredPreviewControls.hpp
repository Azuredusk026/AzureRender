#pragma once

#include "plugins/narrative/NarrativeDocument.hpp"
#include "assets/Layered2DState.hpp"
#include "editor/EditorSession.hpp"
#include "StoryControls.hpp"
#include <algorithm>

namespace azurerender {
// Both inspectors edit the document-local cursor. A comparison never writes
// a preset, changes the project or starts the player.
template<class Observe>
void drawLayeredPreviewControls(EditorSession& session, const Observe& observe) {
    const auto& sequence = narrative::sequence(session);
    const auto cursor = sequence.cursor();
    if (cursor.id.empty() || !sequence.layeredTools()) return;
    const auto change = [&](nlohmann::json values) {
        values["node"] = cursor.id;
        if (!values.contains("seconds")) values["seconds"] = cursor.seconds;
        session.edit("workbench.sequence.seek", values);
    };
    using story::hint;
    using story::label;
    using story::transitionLabel;
    ui::ScopedId scope("layeredPreview");
    ImGui::SeparatorText(label("Viewport Preview","視口預覽"));
    story::PropertyTable fields("preview");
    fields.row(label("Mesh","網格"), [&] {
        bool mesh = cursor.mesh;
        if (ImGui::Checkbox("##mesh", &mesh)) change({{"mesh", mesh}});
        observe("layered.mesh");
        hint(label("Preview mesh deformation.","預覽網格變形。"));
    });
    fields.row(label("Particles","粒子"), [&] {
        bool enabled = cursor.particles;
        const bool available = !sequence.scene()->particles.empty();
        ImGui::BeginDisabled(!available);
        if (ImGui::Checkbox("##particles", &enabled)) change({{"particles", enabled}});
        observe("layered.particles");
        hint(available ? label("Preview particle effects.","預覽粒子效果。") :
                         label("This scene has no particle effects.","此場景沒有粒子效果。"));
        ImGui::EndDisabled();
    });
    fields.row(label("Transition","轉場"), [&] {
        if (ImGui::BeginCombo("##transition", transitionLabel(cursor.mode))) {
            const auto option = [&](const char* mode, bool disabled = false) {
                ImGui::BeginDisabled(disabled);
                if (ImGui::Selectable(transitionLabel(mode), cursor.mode == mode)) change({{"mode", mode}});
                observe(std::string("layered.transition.") + (*mode ? mode : "authored"));
                if (disabled) hint(label("Add a wipe texture to this scene first.","請先在場景中加入擦除紋理。"));
                ImGui::EndDisabled();
            };
            option("");
            option("off");
            for (const auto mode : Layered2DTransition::names)
                option(mode.data(), mode == "wipe" && sequence.scene()->rules.empty());
            ImGui::EndCombo();
        }
        observe("layered.transition");
        hint(label("Preview a transition without changing the story.","預覽轉場，保留原始故事設定。"));
    });
    fields.row(label("From","起始節點"), [&] {
        const char* previous = label("Previous in Outline","大綱中的上一個節點");
        if (ImGui::BeginCombo("##from", cursor.origin.empty() ? previous : cursor.origin.c_str())) {
            if (ImGui::Selectable(previous, cursor.origin.empty())) change({{"origin", ""}, {"originTime", -1}});
            for (const auto& node : sequence.nodes())
                if (ImGui::Selectable(node.id.c_str(), cursor.origin == node.id))
                    change({{"origin", node.id}, {"originTime", -1}});
            ImGui::EndCombo();
        }
        observe("layered.origin");
    });
    if (cursor.mode == "wipe" && !sequence.scene()->rules.empty()) {
        fields.row(label("Texture","紋理"), [&] {
            if (ImGui::BeginCombo("##rule", cursor.rule.empty() ? label("Default","預設") : cursor.rule.c_str())) {
                for (const auto& rule : sequence.scene()->rules)
                    if (ImGui::Selectable(rule.c_str(), cursor.rule == rule)) change({{"rule", rule}});
                ImGui::EndCombo();
            }
            observe("layered.rule");
        });
    }
    const auto& frame = sequence.frame();
    if (frame && frame->transition) {
        const auto& fx = *frame->transition;
        const auto mode = Layered2DTransition::names.at(static_cast<unsigned>(fx.mode));
        fields.row(label("Progress","進度"), [&] {
            ImGui::TextWrapped("%s  %.1f%%  /  %.2f", transitionLabel(mode), fx.progress * 100.F, fx.amount);
        });
    }
}
} // namespace azurerender
