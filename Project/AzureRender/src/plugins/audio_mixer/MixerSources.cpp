#include "MixerPanel.hpp"
#include "editor/EditorSession.hpp"
#include "runtime/AssetTypeRegistry.hpp"
#include <algorithm>

namespace azurerender::audio_mixer {
void PanelFrame::routing() {
    const auto& context = session.context();
    const auto& database = context.assets();
    if (state.assetVersion != database.version() || state.assetVersion==0) {
        state.clips.clear();
        for (const auto& [id,record] : database.records()) {
            if (assetTypeRegistry().matches(record.path,{"audio"})) state.clips.push_back(record.virtualPath);
        }
        std::sort(state.clips.begin(),state.clips.end());
        if (std::find(state.clips.begin(),state.clips.end(),state.asset)==state.clips.end())
            state.asset = state.clips.empty() ? "" : state.clips.front();
        state.assetVersion = database.version();
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme.accent,"声部   /   %s",buses[state.route]);
    ImGui::SameLine(136*dpi);
    ImGui::SetNextItemWidth(std::clamp(ImGui::GetContentRegionAvail().x*.29F,180*dpi,450*dpi));
    const bool opened = ImGui::BeginCombo("##audio",state.asset.empty() ? "工程内暂无音频" : state.asset.c_str());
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
    ImGui::SameLine();
    ImGui::Checkbox("循环",&state.loop);
    observe("loop");
    ImGui::SameLine();
    if (button("添加资产","add",ui::ButtonVariant::Primary,state.asset.empty()))
        run("mixer.add",{{"bus",buses[state.route]},{"asset",state.asset},{"loop",state.loop}});
    const auto* node = context.selectedNode();
    const bool source = node && context.componentData(node->id,"azure.audio-source").is_object();
    if (ImGui::GetContentRegionAvail().x>395*dpi) ImGui::SameLine(0,24*dpi);
    if (button("添加所选音源","source",ui::ButtonVariant::Default,!source))
        run("mixer.add",{{"bus",buses[state.route]},{"node",node->id}});
    ImGui::SameLine();
    if (button("应用到所选音源…","apply",ui::ButtonVariant::Default,!source)) ImGui::OpenPopup("写入混音");
    if (ImGui::BeginPopup("写入混音")) {
        ImGui::Text("将 Master 和 %s 的设置写入 %u 个节点。",buses[state.route],
                    static_cast<unsigned>(context.selectedNodes().size()));
        ImGui::TextUnformatted("替换混音参数，启用计量。保留音源音量，独奏仅用于回环。");
        if (button("应用","confirmApply",ui::ButtonVariant::Primary)) {
            if (run("mixer.apply",{{"bus",buses[state.route]}})) state.receipt = "已写入场景音源，可撤销";
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (button("取消","cancelApply")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (ImGui::GetContentRegionAvail().x>360*dpi) {
        ImGui::SameLine(0,24*dpi);
        ImGui::TextDisabled("单击总线名选择分组    Ctrl + 单击输入数值    0 Hz 旁路");
    }
}

void PanelFrame::voices(bool live) {
    const auto& deck = mixer.deck;
    if (live ? mixer.scene.empty() : deck.tracks().empty()) {
        ImGui::Spacing();
        if (live) ui::emptyState("场景中没有已启用的音源","请为节点配置 azure.audio-source。");
        else ui::emptyState("选择总线并添加声部","可从项目音频或选中节点取样，然后启动无声回环。");
        return;
    }
    const auto flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV |
                       ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_Resizable;
    if (!ImGui::BeginTable("##voices",live ? 6 : 7,flags,{0,0})) return;
    ImGui::TableSetupScrollFreeze(0,1);
    ImGui::TableSetupColumn(live ? "节点" : "总线",ImGuiTableColumnFlags_WidthStretch,1.F);
    ImGui::TableSetupColumn("音源",ImGuiTableColumnFlags_WidthStretch,2.6F);
    ImGui::TableSetupColumn("状态",ImGuiTableColumnFlags_WidthFixed,80*dpi);
    ImGui::TableSetupColumn("游标 / 秒",ImGuiTableColumnFlags_WidthFixed,164*dpi);
    ImGui::TableSetupColumn("有效增益",ImGuiTableColumnFlags_WidthFixed,92*dpi);
    ImGui::TableSetupColumn("原生包络  /  滤波后、增益前",ImGuiTableColumnFlags_WidthStretch,1.7F);
    if (!live) ImGui::TableSetupColumn("操作",ImGuiTableColumnFlags_WidthFixed,62*dpi);
    ImGui::TableHeadersRow();
    unsigned remove = 0;
    const auto count = live ? mixer.scene.size() : deck.tracks().size();
    for (std::size_t i=0; i<count; ++i) {
        const auto* t = live ? nullptr : &deck.tracks()[i];
        const auto* v = live ? &mixer.scene[i] : nullptr;
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(theme.accent,"%s",v ? v->node.c_str() : buses[t->bus]);
        ImGui::TableNextColumn();
        if (v) ImGui::TextUnformatted(v->asset.c_str());
        else ImGui::Text("%s   %s",t->source.file.filename().u8string().c_str(),t->source.node.c_str());
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",v ? v->asset.c_str() : t->source.asset.c_str());
        ImGui::TableNextColumn();
        if (v) ImGui::TextUnformatted(v->playing ? "播放" : "停止");
        else ImGui::TextUnformatted(!deck.active(*t) ? "停止" : deck.paused() ? "暂停" :
                                    t->source.loop ? "循环" : "播放");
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
        if (v && !v->metered) ImGui::TextDisabled("计量已关闭");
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
        if (button("移除","remove."+std::to_string(t->id))) remove=t->id;
    }
    ImGui::EndTable();
    if (remove) run("mixer.remove",{{"id",remove}});
}

void PanelFrame::scene() {
    ImGui::TextColored(theme.accent,"Play   /   场景声部     %s",mixer.sceneDevice ? "设备输出" : "运行时回环");
    ImGui::SameLine(0,28*dpi);
    ImGui::TextDisabled("只读监视    停止 Play 后可返回混音预览");
    ImGui::Separator();
    voices(true);
}
}
