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
    const auto* action = needsClip ? caption("Assign AudioClip","指定音訊片段") :
        inactive ? caption("Enable Audio Source","啟用音訊來源") :
        hasSource ? caption("Apply to Selected…","套用至所選物件…") :
        node ? caption("Add Audio Source","加入音訊來源") : caption("Create Audio Source","建立音訊來源");
    const auto* help = noClip ?
        caption("Import an AudioClip, then assign it to an Audio Source.","匯入音訊片段，再指定給音訊來源。") :
        caption("Choose a bus and a clip, then add a source or a test voice.",
                "選擇匯流排和音訊片段，再加入音訊來源或試聽聲部。");
    const bool disabled = (needsClip && noClip) || c.scenePath().extension()!=".azurelevel";
    ui::EmptyStateCardSpec card{caption("No scene Audio Sources routed to the mixer","場景尚無音訊來源連接至混音器"),help,action,
        caption("Create Test Voice","建立試聽聲部"),disabled,noClip};
    const auto* importClip = caption("Import an AudioClip first.","請先匯入音訊片段。");
    card.primaryTooltip = disabled ? (noClip ? importClip : caption("Open a project scene first.","請先開啟專案場景。")) :
        caption("Use the selected bus. Save the scene to keep the routing.","使用所選匯流排。儲存場景以保留音訊路由。");
    card.secondaryTooltip = noClip ? importClip :
        caption("Preview the chosen clip without changing the scene.","試聽所選片段，保持場景不變。");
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
        route = button(action,"addSource",card.primaryTooltip.c_str(),ui::ButtonVariant::Default,disabled);
        if (mixer.deck.tracks().empty()) {
            ui::nextToolbarItem(ui::buttonWidth(card.secondary.c_str()));
            if (button(card.secondary.c_str(),"testVoice",card.secondaryTooltip.c_str(),ui::ButtonVariant::Default,noClip))
                addTest();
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
            state.receipt = caption("Audio Source added. Save the scene to keep it.","已加入音訊來源。請儲存場景以保留變更。");
        }
    }
}

void PanelFrame::routing() {
    const auto& context = session.context();
    const auto* bus = caption("Bus","匯流排");
    const auto* clipLabel = caption("Clip","片段");
    const auto* loop = ui::tr("Loop");
    const auto* add = caption("Add Clip","加入片段");
    const auto* sourceLabel = caption("Add Selected","加入所選音源");
    const auto* applyLabel = caption("Apply to Selected…","套用至所選物件…");
    const auto* actions = caption("Sources…","音訊來源…");
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float room = ImGui::GetContentRegionAvail().x;
    float busWidth = 0;
    for (std::size_t i=1; i<buses.size(); ++i) busWidth = std::max(busWidth,ui::buttonWidth(busName(i)));
    busWidth += ImGui::GetFrameHeight();
    const float labelWidth = ImGui::CalcTextSize(bus).x + ImGui::CalcTextSize(clipLabel).x + ImGui::CalcTextSize(loop).x;
    const float clipSpace = room-labelWidth-ImGui::GetFrameHeight()-busWidth-ui::buttonWidth(add)-7*gap;
    const float sourceWidth = ui::buttonWidth(sourceLabel)+ui::buttonWidth(applyLabel)+gap;
    const bool collapse = clipSpace<sourceWidth+140*dpi;
    const float buttons = collapse ? ui::buttonWidth(actions) : sourceWidth;
    const float clipWidth = std::clamp(clipSpace-buttons,90*dpi,420*dpi);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(bus);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(busWidth);
    const bool busOpen = ImGui::BeginCombo("##bus-route",busName(state.route));
    if (busOpen) {
        for (std::size_t i=1; i<buses.size(); ++i) {
            if (ImGui::Selectable(busName(i),state.route==i)) state.route = i;
            observe(std::string("route.")+buses[i]);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip(caption("Route new clips to %s.","將新片段送到%s。"),busName(i));
        }
        ImGui::EndCombo();
    }
    observe("route");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",caption("Choose a bus for new clips and sources.",
                                                               "為新增的片段與音訊來源選擇匯流排。"));
    ui::nextToolbarItem(ImGui::CalcTextSize(clipLabel).x+gap+clipWidth);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(clipLabel);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(clipWidth);
    const bool noClip = state.asset.empty();
    const auto* importClip = caption("Import an AudioClip in the Project first.","請先在專案中匯入音訊片段。");
    const bool opened = ImGui::BeginCombo("##audio",noClip ? caption("No AudioClips","沒有音訊片段") : state.asset.c_str());
    if (opened) {
        if (noClip) ImGui::TextDisabled("%s",importClip);
        for (std::size_t i=0; i<state.clips.size(); ++i) {
            const auto& clip = state.clips[i];
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(clip.c_str(),state.asset==clip)) state.asset = clip;
            observe("option."+std::to_string(i));
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",clip.c_str());
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    observe("asset");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",noClip ? importClip : state.asset.c_str());
    ui::nextToolbarItem(ImGui::CalcTextSize(loop).x+gap+ImGui::GetFrameHeight());
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(loop);
    ImGui::SameLine();
    ImGui::Checkbox("##loop",&state.loop);
    observe("loop");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",caption("Repeat new clips during preview.","循環播放新加入的預覽片段。"));
    ui::nextToolbarItem(ui::buttonWidth(add));
    if (button(add,"add",noClip ? importClip : caption("Preview the chosen clip on this bus.","在這個匯流排試聽所選片段。"),
               ui::ButtonVariant::Default,noClip))
        run("mixer.add",{{"bus",buses[state.route]},{"asset",state.asset},{"loop",state.loop}});
    const auto* node = context.selectedNode();
    const auto source = node ? context.componentData(node->id,"azure.audio-source") : Json{};
    const bool playable = source.is_object() && source.value("enabled",true) && !source.value("asset","").empty();
    const auto* addTip = playable ?
        caption("Preview the selected Audio Source on this bus.","在這個匯流排試聽所選的音訊來源。") :
        caption("Select an enabled Audio Source with an AudioClip.","請選擇已啟用且已指定音訊片段的音訊來源。");
    const auto* applyTip = source.is_object() ?
        caption("Copy the current mix to the selected Audio Sources.","將目前的混音設定複製到所選音訊來源。") :
        caption("Select a GameObject with an Audio Source.","請選擇含有音訊來源的遊戲物件。");
    ui::nextToolbarItem(buttons);
    bool addSource = false, apply = false;
    if (collapse) {
        if (button(actions,"sources",caption("Preview or route selected Audio Sources.","試聽或設定所選音訊來源的路由。")))
            ImGui::OpenPopup("##sources");
        if (ImGui::BeginPopup("##sources")) {
            addSource = menuItem(sourceLabel,"source",addTip,playable);
            apply = menuItem(applyLabel,"apply",applyTip,source.is_object());
            ImGui::EndPopup();
        }
    } else {
        addSource = button(sourceLabel,"source",addTip,ui::ButtonVariant::Default,!playable);
        ImGui::SameLine();
        apply = button(applyLabel,"apply",applyTip,ui::ButtonVariant::Default,!source.is_object());
    }
    if (addSource) run("mixer.add",{{"bus",buses[state.route]},{"node",node->id}});
    if (apply) ImGui::OpenPopup("##apply");
    if (!mixer.routedSources()) sourceGuide();
    if (ImGui::BeginPopup("##apply")) {
        ImGui::Text(caption("Apply Master and %s to %u selected Audio Sources?","將主輸出和%s套用至所選的 %u 個音訊來源？"),
                    busName(state.route),
                    static_cast<unsigned>(context.selectedNodes().size()));
        ImGui::TextUnformatted(caption("Replaces routing and enables metering. Source volume and Solo stay separate.",
                                       "更新路由並啟用電平表。來源音量與獨奏設定維持不變。"));
        if (button("Apply","confirmApply",caption("Update the selected Audio Sources.","更新所選音訊來源。"),
                   ui::ButtonVariant::Primary)) {
            if (run("mixer.apply",{{"bus",buses[state.route]}}))
                state.receipt = caption("Routing applied to the scene.","已將路由套用至場景。");
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (button("Cancel","cancelApply",caption("Keep the current routing.","保留目前的路由。"))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

void PanelFrame::voices(bool live) {
    const auto& deck = mixer.deck;
    if (live && mixer.scene.empty()) {
        ui::emptyState(caption("No active Audio Sources","沒有使用中的音訊來源"),
                       caption("Stop Play mode to add an Audio Source and assign an AudioClip.",
                               "停止播放模式以新增音訊來源並指定音訊片段。"));
        return;
    }
    if (!live && deck.tracks().empty()) {
        if (mixer.routedSources()) ui::emptyState(caption("Preview an Audio Source","試聽音訊來源"),
            caption("Choose a bus, select a GameObject with an Audio Source, then click Add Selected.",
                    "選擇匯流排和含音訊來源的遊戲物件，按一下「加入所選音源」。"));
        return;
    }
    const auto flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_ScrollX | ImGuiTableFlags_BordersInnerV |
                       ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_Resizable;
    const auto room = ImGui::GetContentRegionAvail();
    if (!ImGui::BeginTable("##voices",live ? 6 : 7,flags,{0,std::max(100*dpi,room.y)},
                           std::max(860*dpi,room.x-ImGui::GetStyle().ScrollbarSize))) return;
    ImGui::TableSetupScrollFreeze(0,1);
    ImGui::TableSetupColumn(live ? ui::tr("GameObject") : caption("Bus","匯流排"),ImGuiTableColumnFlags_WidthStretch,1.2F);
    ImGui::TableSetupColumn(ui::tr("Audio Source"),ImGuiTableColumnFlags_WidthStretch,2.6F);
    ImGui::TableSetupColumn(ui::tr("Status"),ImGuiTableColumnFlags_WidthFixed,80*dpi);
    ImGui::TableSetupColumn(caption("Position (s)","位置（秒）"),ImGuiTableColumnFlags_WidthFixed,164*dpi);
    ImGui::TableSetupColumn(caption("Output Gain","輸出增益"),ImGuiTableColumnFlags_WidthFixed,92*dpi);
    ImGui::TableSetupColumn(caption("Envelope (pre-gain)","包絡（增益前）"),ImGuiTableColumnFlags_WidthStretch,1.7F);
    if (!live) ImGui::TableSetupColumn(caption("Actions","操作"),ImGuiTableColumnFlags_WidthFixed,72*dpi);
    ImGui::TableHeadersRow();
    unsigned remove = 0;
    const auto count = live ? mixer.scene.size() : deck.tracks().size();
    for (std::size_t i=0; i<count; ++i) {
        const auto* t = live ? nullptr : &deck.tracks()[i];
        const auto* v = live ? &mixer.scene[i] : nullptr;
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(theme.accent,"%s",v ? v->node.c_str() : busName(t->bus));
        ImGui::TableNextColumn();
        if (v) ImGui::TextUnformatted(v->asset.c_str());
        else ImGui::Text("%s   %s",t->source.file.filename().u8string().c_str(),t->source.node.c_str());
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",v ? v->asset.c_str() : t->source.asset.c_str());
        ImGui::TableNextColumn();
        const bool playing = v ? v->playing : deck.active(*t);
        ImGui::TextUnformatted(!playing ? caption("Stopped","已停止") : t && deck.paused() ? caption("Paused","已暫停") :
                               t && t->source.loop ? caption("Looping","循環播放") : caption("Playing","播放中"));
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
        if (v && !v->metered) ImGui::TextDisabled("%s",caption("Metering off","電平表已關閉"));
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
        if (button("Remove","remove."+std::to_string(t->id),
                   caption("Remove this voice from the preview.","從預覽中移除這個聲部。"))) remove=t->id;
    }
    ImGui::EndTable();
    if (remove) run("mixer.remove",{{"id",remove}});
}

void PanelFrame::scene() {
    if (ui::beginToolbarStrip("##live")) {
        const auto moreX = ImGui::GetCursorPosX()+std::max(0.F,ImGui::GetContentRegionAvail().x-1.2F*ImGui::GetFrameHeight());
        const auto* label = mixer.sceneDevice ? caption("Scene Audio · Device","場景音訊 · 裝置") :
                                                caption("Scene Audio · Silent","場景音訊 · 靜音");
        if (ImGui::GetCursorPosX()+ui::buttonWidth(label)<moreX) {
            ImGui::TextColored(theme.accent,"%s",label);
            ImGui::SameLine();
            const auto* note = caption("Read only. Stop Play mode to edit the mix.","唯讀。請停止播放模式以編輯混音。");
            if (ImGui::GetCursorPosX()+ui::buttonWidth(note)<moreX) {
                ImGui::TextDisabled("%s",note);
                ImGui::SameLine();
            }
        }
        ImGui::SetCursorPosX(moreX);
        ui::toolbarOverflowMenu("##more",[&] { expandItem(); },caption("Mixer view","混音器檢視"));
        observe("overflow");
    }
    ui::endToolbarStrip();
    observe("toolbar");
    voices(true);
}
}
