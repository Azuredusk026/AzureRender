#include "MixerPanel.hpp"
#include "editor/EditorSession.hpp"
#include <algorithm>

namespace azurerender::audio_mixer {
void PanelFrame::sourceGuide() {
    const auto& c = session.context();
    const auto* node = c.selectedNodes().size()==1 ? c.selectedNode() : nullptr;
    const auto source = node ? c.componentData(node->id,"azure.audio-source") : Json{};
    const bool hasSource = source.is_object();
    const bool needsClip = hasSource && source.value("asset","").empty();
    const bool inactive = hasSource && !source.value("enabled",true);
    const bool noClip = state.asset.empty();
    const auto* action = needsClip ? "Assign AudioClip" : inactive ? "Enable Audio Source" :
        hasSource ? "Apply to Selected…" : node ? "Add Audio Source" : "Create Audio Source";
    const auto* help = noClip ? "Import an AudioClip in the Project, then assign it to an Audio Source." :
        "Choose a bus and a clip. Apply copies the bus settings to the Audio Source on your GameObject.";
    const bool disabled = (needsClip && noClip) || c.scenePath().extension()!=".azurelevel";
    ui::EmptyStateCardSpec card{ui::tr("No Audio Sources routed to the mixer"),ui::tr(help),ui::tr(action),
        ui::tr("Create Test Voice"),disabled,noClip};
    card.primaryTooltip = ui::tr(disabled ? (noClip ? "Import an AudioClip first." : "Open a project scene first.") :
        "Use the selected bus. Save the scene to keep the routing.");
    card.secondaryTooltip = ui::tr(noClip ? "Import an AudioClip first." :
        "Preview the chosen clip without changing the scene.");
    const auto addTest = [&] {
        run("mixer.add",{{"bus",buses[state.route]},{"asset",state.asset},{"loop",state.loop}});
    };
    bool route = false;
    if (mixer.deck.tracks().empty() && ImGui::GetContentRegionAvail().y>=135*dpi) {
        const auto pos = ImGui::GetCursorScreenPos(), area = ImGui::GetContentRegionAvail();
        if (ui.observeRect) ui.observeRect("audio.guide",{pos.x,pos.y,area.x,area.y});
        const auto choice = ui::emptyStateCard(card);
        if (choice==ui::EmptyStateAction::Secondary) addTest();
        route = choice==ui::EmptyStateAction::Primary;
    } else {
        ImGui::TextWrapped("%s",card.title.c_str());
        ui::nextToolbarItem(ui::buttonWidth(card.primary.c_str()));
        route = button(action,"addSource",ui::ButtonVariant::Primary,disabled);
        ui::disabledHint(disabled,card.primaryTooltip.c_str());
        if (mixer.deck.tracks().empty()) {
            ui::nextToolbarItem(ui::buttonWidth(card.secondary.c_str()));
            if (button("Create Test Voice","testVoice",ui::ButtonVariant::Default,noClip)) addTest();
            ui::disabledHint(noClip,card.secondaryTooltip.c_str());
            ImGui::TextWrapped("%s",card.description.c_str());
        }
    }
    if (!route) return;
    if (needsClip) run("component.field",{{"type","azure.audio-source"},{"field","asset"},{"value",state.asset}});
    else if (inactive) run("component.field",{{"type","azure.audio-source"},{"field","enabled"},{"value",true}});
    else if (hasSource) ImGui::OpenPopup("##apply");
    else {
        Json args{{"bus",buses[state.route]},{"asset",state.asset}};
        if (node) args["node"] = node->id;
        if (run("mixer.add-source",args)) {
            session.selection().requestReveal();
            state.receipt = ui::tr("Audio Source added. Save the scene to keep it.");
        }
    }
}

void PanelFrame::routing() {
    const auto& context = session.context();
    ImGui::SetNextItemWidth(108*dpi);
    if (ImGui::BeginCombo("##bus-route",ui::tr(buses[state.route]))) {
        for (std::size_t i=1; i<buses.size(); ++i) {
            if (ImGui::Selectable(ui::tr(buses[i]),state.route==i)) state.route = i;
            observe(std::string("route.")+buses[i]);
        }
        ImGui::EndCombo();
    }
    ui::nextToolbarItem(154*dpi);
    ImGui::SetNextItemWidth(std::clamp(ImGui::GetContentRegionAvail().x*.29F,148*dpi,395*dpi));
    const bool opened = ImGui::BeginCombo("##audio",state.asset.empty() ? ui::tr("No AudioClips") : state.asset.c_str());
    observe("asset");
    if (opened) {
        for (std::size_t i=0; i<state.clips.size(); ++i) {
            const auto& clip = state.clips[i];
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(clip.c_str(),state.asset==clip)) state.asset = clip;
            observe("option."+std::to_string(i));
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ui::nextToolbarItem(68*dpi);
    ImGui::Checkbox(ui::tr("Loop"),&state.loop);
    observe("loop");
    ui::nextToolbarItem(ui::buttonWidth(ui::tr("Add Clip")));
    if (button("Add Clip","add",ui::ButtonVariant::Primary,state.asset.empty()))
        run("mixer.add",{{"bus",buses[state.route]},{"asset",state.asset},{"loop",state.loop}});
    ui::disabledHint(state.asset.empty(),ui::tr("Import an AudioClip in the Project first."));
    const auto* node = context.selectedNode();
    const auto source = node ? context.componentData(node->id,"azure.audio-source") : Json{};
    const bool playable = source.is_object() && source.value("enabled",true) && !source.value("asset","").empty();
    ui::nextToolbarItem(ui::buttonWidth(ui::tr("Add Selected")));
    if (button("Add Selected","source",ui::ButtonVariant::Default,!playable))
        run("mixer.add",{{"bus",buses[state.route]},{"node",node->id}});
    ui::disabledHint(!playable,ui::tr("Select an enabled Audio Source with an AudioClip."));
    ui::nextToolbarItem(ui::buttonWidth(ui::tr("Apply to Selected…")));
    if (button("Apply to Selected…","apply",ui::ButtonVariant::Default,!source.is_object()))
        ImGui::OpenPopup("##apply");
    ui::disabledHint(!source.is_object(),ui::tr("Select a GameObject with an Audio Source."));
    if (!mixer.routedSources()) sourceGuide();
    if (ImGui::BeginPopup("##apply")) {
        ImGui::Text(ui::tr("Apply Master and %s to %u selected Audio Sources?"),ui::tr(buses[state.route]),
                    static_cast<unsigned>(context.selectedNodes().size()));
        ImGui::TextUnformatted(ui::tr("Replaces routing and enables metering. Source volume and Solo stay separate."));
        if (button("Apply","confirmApply",ui::ButtonVariant::Primary)) {
            if (run("mixer.apply",{{"bus",buses[state.route]}})) state.receipt = ui::tr("Routing applied to the scene.");
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (button("Cancel","cancelApply")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

void PanelFrame::voices(bool live) {
    const auto& deck = mixer.deck;
    if (live && mixer.scene.empty()) {
        ui::emptyState(ui::tr("No active Audio Sources"),ui::tr("Stop Play mode to add an Audio Source and assign an AudioClip."));
        return;
    }
    if (!live && deck.tracks().empty()) {
        if (mixer.routedSources()) ui::emptyState(ui::tr("Preview an Audio Source"),
            ui::tr("Choose a bus, select a GameObject with an Audio Source, then click Add Selected."));
        return;
    }
    const auto flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV |
                       ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_Resizable;
    if (!ImGui::BeginTable("##voices",live ? 6 : 7,flags,{0,std::max(100*dpi,ImGui::GetContentRegionAvail().y)})) return;
    ImGui::TableSetupScrollFreeze(0,1);
    ImGui::TableSetupColumn(ui::tr(live ? "GameObject" : "Bus"),ImGuiTableColumnFlags_WidthStretch,1.F);
    ImGui::TableSetupColumn(ui::tr("Audio Source"),ImGuiTableColumnFlags_WidthStretch,2.6F);
    ImGui::TableSetupColumn(ui::tr("Status"),ImGuiTableColumnFlags_WidthFixed,80*dpi);
    ImGui::TableSetupColumn(ui::tr("Position (s)"),ImGuiTableColumnFlags_WidthFixed,164*dpi);
    ImGui::TableSetupColumn(ui::tr("Output Gain"),ImGuiTableColumnFlags_WidthFixed,92*dpi);
    ImGui::TableSetupColumn(ui::tr("Envelope (pre-gain)"),ImGuiTableColumnFlags_WidthStretch,1.7F);
    if (!live) ImGui::TableSetupColumn(ui::tr("Actions"),ImGuiTableColumnFlags_WidthFixed,62*dpi);
    ImGui::TableHeadersRow();
    unsigned remove = 0;
    const auto count = live ? mixer.scene.size() : deck.tracks().size();
    for (std::size_t i=0; i<count; ++i) {
        const auto* t = live ? nullptr : &deck.tracks()[i];
        const auto* v = live ? &mixer.scene[i] : nullptr;
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(theme.accent,"%s",v ? v->node.c_str() : ui::tr(buses[t->bus]));
        ImGui::TableNextColumn();
        if (v) ImGui::TextUnformatted(v->asset.c_str());
        else ImGui::Text("%s   %s",t->source.file.filename().u8string().c_str(),t->source.node.c_str());
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",v ? v->asset.c_str() : t->source.asset.c_str());
        ImGui::TableNextColumn();
        if (v) ImGui::TextUnformatted(ui::tr(v->playing ? "Playing" : "Stopped"));
        else ImGui::TextUnformatted(ui::tr(!deck.active(*t) ? "Stopped" : deck.paused() ? "Paused" :
                                   t->source.loop ? "Looping" : "Playing"));
        ImGui::TableNextColumn();
        if (v) ImGui::Text("%.3f",v->cursor);
        else ImGui::Text("%.3f  /  %.3f",deck.position(*t),t->format.duration);
        ImGui::TableNextColumn();
        if (v) ImGui::Text("%.3f",v->gain);
        else {
            const auto mix = deck.settings().output(t->bus);
            ImGui::Text("%.3f",game::outputVolume(t->source.volume,&mix));
        }
        ImGui::TableNextColumn();
        if (v && !v->metered) ImGui::TextDisabled("%s",ui::tr("Metering off"));
        else {
            const auto value = v ? v->envelope : deck.envelope(*t);
            ImGui::Text("%.4f",value);
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram,theme.accent);
            ImGui::ProgressBar(value,{-1,ImGui::GetTextLineHeight()},"");
            ImGui::PopStyleColor();
        }
        if (v) continue;
        ImGui::TableNextColumn();
        if (button("Remove","remove."+std::to_string(t->id))) remove=t->id;
    }
    ImGui::EndTable();
    if (remove) run("mixer.remove",{{"id",remove}});
}

void PanelFrame::scene() {
    ImGui::TextColored(theme.accent,ui::tr("Play   /   Scene Voices    %s"),ui::tr(mixer.sceneDevice ? "Device" : "Loopback"));
    ImGui::SameLine(0,28*dpi);
    ImGui::TextDisabled("%s",ui::tr("Read only. Stop Play mode to return to the Audio Mixer."));
    ImGui::Separator();
    voices(true);
}
}
