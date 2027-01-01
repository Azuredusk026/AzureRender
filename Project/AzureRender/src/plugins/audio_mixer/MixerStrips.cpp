#include "MixerPanel.hpp"
#include "editor/EditorSession.hpp"
#include "ui/UiScopes.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string_view>

namespace azurerender::audio_mixer {
namespace {
float db(float value) { return 20.F*std::log10(std::max(1.e-6F,value)); }
std::string reading(float gain) {
    if (gain < 1.e-6F) return "-inf";
    char text[32];
    std::snprintf(text,sizeof text,"%.1f",db(gain));
    return text;
}

const char* muteHint(bool muted) {
    return muted ? caption("Restore sound on this bus.","解除這個匯流排的靜音。") :
                   caption("Silence this bus without pausing playback.","將這個匯流排靜音並繼續播放。");
}

const char* soloHint(bool solo) {
    return solo ? caption("Return to the full mix.","恢復所有匯流排的混音。") :
                  caption("Listen to only this bus in the preview.","預覽時只聽取這個匯流排。");
}
}

void PanelFrame::control(std::size_t bus,const std::string& field,Json value,bool drag) {
    const auto merge = drag ? std::string("mixer.")+buses[bus]+"."+field : "";
    run("mixer.control",{{"bus",buses[bus]},{field,std::move(value)}},merge);
}

void PanelFrame::meters(const Level& level, float height, float width) {
    const auto origin = ImGui::GetCursorScreenPos();
    auto* draw = ImGui::GetWindowDrawList();
    const float bar = std::clamp((width-44*dpi)*.5F,8*dpi,56*dpi);
    const float gap = 5*dpi;
    const float bottom = origin.y+height;
    const auto y = [&](float value) { return origin.y + std::clamp(-value/60.F,0.F,1.F)*height; };
    for (int lane=0; lane<2; ++lane) {
        const float x = origin.x+(bar+gap)*lane;
        const auto value = lane ? level.rms : level.peak;
        draw->AddRectFilled({x,origin.y},{x+bar,bottom},ImGui::GetColorU32(theme.control),2*dpi);
        const float top = y(db(value));
        const auto fill = [&](float low,float high,ImVec4 color) {
            const auto start = std::max(y(high),top);
            if (start < y(low)) draw->AddRectFilled({x,start},{x+bar,y(low)},ImGui::GetColorU32(color));
        };
        fill(-60,-12,lane ? theme.selectedHover : theme.accent);
        fill(-12,-3,theme.warning);
        fill(-3,0,theme.error);
        if (!lane && level.hold>.001F)
            draw->AddLine({x,y(db(level.hold))},{x+bar,y(db(level.hold))},ImGui::GetColorU32(theme.text),2*dpi);
    }
    for (int mark : {0,-6,-12,-24,-36,-48,-60}) {
        const float row = y(static_cast<float>(mark));
        const auto tick = origin.x+2*(bar+gap);
        draw->AddLine({tick,row},{tick+6*dpi,row},ImGui::GetColorU32(theme.muted));
        draw->AddText({tick+10*dpi,std::clamp(row-ImGui::GetTextLineHeight()*.5F,origin.y,
                       bottom-ImGui::GetTextLineHeight())},ImGui::GetColorU32(theme.muted),std::to_string(mark).c_str());
    }
    ImGui::Dummy({width,height});
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",caption(
        "Peak and average (RMS) levels after gain, in decibels relative to full scale. The line holds the peak.",
        "增益後的峰值與均方根電平，以相對滿刻度的分貝表示。橫線標示保留的峰值。"));
}

void PanelFrame::busMenu(std::size_t bus) {
    const auto& settings = mixer.deck.settings();
    const bool solo = bus && settings.solo==bus;
    const bool muted = settings.channels[bus].muted;
    const auto id = std::string(buses[bus])+".context.";
    ImGui::TextDisabled("%s",busName(bus));
    ImGui::Separator();
    if (menuItem(caption("Reset Bus","重設匯流排"),id+"reset",
                 caption("Restore the defaults for this bus only.","僅還原這個匯流排的預設值。")) &&
        run("mixer.reset",{{"bus",buses[bus]}})) state.receipt = caption("Bus reset.","已重設匯流排。");
    if (menuItem("Mute",id+"mute",muteHint(muted),true,muted)) control(bus,"muted",!muted);
    if (menuItem(caption("Solo","獨奏"),id+"solo",bus ? soloHint(solo) :
                 caption("Choose a single bus to solo. Master controls the whole mix.",
                         "請選擇個別匯流排進行獨奏。主輸出控制整個混音。"),bus!=0,solo))
        control(bus,"solo",!solo);
}

void PanelFrame::strip(std::size_t bus) {
    if (ImGui::BeginPopupContextWindow("##bus")) {
        busMenu(bus);
        ImGui::EndPopup();
    }
    const auto& deck = mixer.deck;
    const auto& settings = deck.settings();
    const auto channel = settings.channels[bus];
    const auto& level = deck.levels()[bus];
    const std::string key = std::string(buses[bus])+".";
    const bool solo = bus && settings.solo==bus;
    const bool suppressed = bus && ((settings.solo && !solo) || settings.channels[0].muted);
    const auto count = std::count_if(deck.tracks().begin(),deck.tracks().end(),[&](const auto& track) {
        return (!bus || track.bus==bus) && deck.running() && deck.active(track);
    });
    const auto width = ImGui::GetContentRegionAvail().x;
    const auto gap = ImGui::GetStyle().ItemSpacing;
    const float half = (width-gap.x)*.5F;
    const bool selected = bus && state.route==bus;
    if (bus) {
        if (button(busName(bus),key+"select",caption("Route new preview clips and selected sources to this bus.",
                    "將新增的預覽片段和所選音訊來源送到這個匯流排。"),ui::ButtonVariant::Toolbar,false,selected,width))
            state.route = bus;
    } else {
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(theme.accent,"%s",busName(bus));
        observe(key+"select");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",caption(
            "Combined output from every bus. Right-click for bus controls.","所有匯流排的合併輸出。按右鍵可管理匯流排。"));
    }
    ImGui::TextColored(channel.muted ? theme.error : solo ? theme.warning : theme.muted,"%s   %u",
        channel.muted ? caption("Muted","靜音") : suppressed ? caption("Off","關閉") :
        solo ? caption("Solo","獨奏") : caption("Voices","聲部"),static_cast<unsigned>(count));
    ImGui::SameLine();
    ImGui::TextColored(level.peak>=1 ? theme.error : theme.text,"%s dB",reading(channel.gain).c_str());
    ImGui::Separator();
    const float fader = std::min(52*dpi,width*.28F);
    const float groupWidth = std::min(width,fader+168*dpi);
    const float indent = (width-groupWidth)*.5F;
    const float left = ImGui::GetCursorPosX()+indent;
    ImGui::SetCursorPosX(left);
    ImGui::TextDisabled("%s",ui::tr("Gain"));
    ImGui::SameLine(left+fader+12*dpi);
    ImGui::TextDisabled("%s",caption("Peak","峰值"));
    ImGui::SameLine(left+fader+17*dpi+(groupWidth-fader-56*dpi)*.5F);
    ImGui::TextDisabled("%s",caption("RMS","平均"));
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",caption("Average signal level (root mean square).","平均訊號電平（均方根）。"));
    const float remaining = 5*(ImGui::GetFrameHeight()+gap.y)+2*ImGui::GetTextLineHeightWithSpacing()+20*dpi;
    const float h = std::clamp(ImGui::GetContentRegionAvail().y-remaining,140*dpi,440*dpi);
    ImGui::SetCursorPosX(left);
    float gain = channel.gain;
    ImGui::PushStyleColor(ImGuiCol_SliderGrab,channel.muted || suppressed ? theme.muted : theme.accent);
    if (ImGui::VSliderFloat("##gain",{fader,h},&gain,0,1,"",ImGuiSliderFlags_AlwaysClamp))
        control(bus,"gain",gain,true);
    ImGui::PopStyleColor();
    observe(key+"fader");
    if (ImGui::IsItemDeactivatedAfterEdit()) session.edits().endContinuousEdit();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip(caption("Gain %.3f    %s dB","增益 %.3f    %s dB"),gain,reading(gain).c_str());
    ImGui::SameLine(0,12*dpi);
    meters(level,h,groupWidth-fader-12*dpi);
    observe(key+"meters");
    ImGui::TextColored(level.peak>=1 ? theme.error : theme.text,caption("Peak   %s dBFS","峰值   %s dBFS"),reading(level.peak).c_str());
    ImGui::TextDisabled(caption("RMS    %s dBFS","平均   %s dBFS"),reading(level.rms).c_str());
    using Style = ui::ButtonVariant;
    if (button("Mute",key+"mute",muteHint(channel.muted),channel.muted ? Style::Danger : Style::Default,false,false,half))
        control(bus,"muted",!channel.muted);
    ImGui::SameLine();
    if (bus) {
        if (button(caption("Solo","獨奏"),key+"solo",soloHint(solo),Style::Default,false,solo,half))
            control(bus,"solo",!solo);
    } else if (button(caption("End Solo","結束獨奏"),key+"clear",settings.solo ? soloHint(true) :
                       caption("No bus is playing solo.","目前沒有匯流排獨奏。"),Style::Default,!settings.solo,false,half))
        control(settings.solo,"solo",false);
    ImGui::Separator();
    const auto* low = caption("Low Pass","低通");
    const auto* high = caption("High Pass","高通");
    const auto flags = ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_NoPadOuterX;
    if (!ImGui::BeginTable("##properties",2,flags)) return;
    ImGui::TableSetupColumn("##label",ImGuiTableColumnFlags_WidthFixed,
        std::max({width*.32F,ImGui::CalcTextSize(low).x,ImGui::CalcTextSize(high).x}));
    ImGui::TableSetupColumn("##control",ImGuiTableColumnFlags_WidthStretch);
    const auto field = [&](const char* label) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(ui::tr(label));
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-1);
    };
    const auto end = [&](const char* name,const char* tip) {
        observe(key+name);
        if (ImGui::IsItemDeactivatedAfterEdit()) session.edits().endContinuousEdit();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",tip);
    };
    field("Gain");
    if (ImGui::DragFloat("##fine",&gain,.005F,0,1,"%.3f",ImGuiSliderFlags_AlwaysClamp))
        control(bus,"gain",gain,true);
    end("gain",caption("Drag to adjust gain, or Ctrl-click to enter a value from 0 to 1.",
                       "拖曳調整增益，或按住 Ctrl 點選以輸入 0 到 1 的數值。"));
    field(caption("Pitch","音高"));
    float pitch = channel.pitch;
    if (ImGui::DragFloat("##pitch",&pitch,.01F,.25F,4.F,"%.2f x",ImGuiSliderFlags_AlwaysClamp))
        control(bus,"pitch",pitch,true);
    end("pitch",caption("Playback rate and pitch multiplier, from 0.25 to 4.","播放速率與音高倍率，範圍為 0.25 到 4。"));
    const auto cutoff = [&](const char* label,const char* id,int hz) {
        field(label);
        if (ImGui::DragInt(id,&hz,10.F,0,20000,"%d Hz",ImGuiSliderFlags_AlwaysClamp)) control(bus,id+2,hz,true);
        end(id+2,caption("0 Hz bypasses the filter. Ctrl-click to enter a frequency.",
                         "0 Hz 表示略過濾波器。按住 Ctrl 點選以輸入頻率。"));
    };
    cutoff(low,"##lowPassHz",static_cast<int>(channel.lowPassHz));
    cutoff(high,"##highPassHz",static_cast<int>(channel.highPassHz));
    ImGui::EndTable();
}

void PanelFrame::compact() {
    if (!ImGui::BeginTable("##quick",7,ImGuiTableFlags_BordersInnerV|ImGuiTableFlags_SizingStretchSame)) return;
    ImGui::TableNextRow();
    for (std::size_t i=0; i<buses.size(); ++i) {
        ImGui::TableNextColumn();
        ui::ScopedId id(static_cast<int>(i));
        ImGui::BeginGroup();
        const auto& level = mixer.deck.levels()[i];
        const auto& c = mixer.deck.settings().channels[i];
        const float space = ImGui::GetContentRegionAvail().x;
        const auto* name = busName(i);
        const auto peak = reading(level.peak);
        const auto label = std::string(name)+"  "+peak;
        const auto* compact = ImGui::CalcTextSize(name).x>space && std::string_view(buses[i])=="SFX" ?
            caption("Sounds","音效") : name;
        ImGui::TextColored(c.muted ? theme.error : theme.text,"%s",
            ImGui::CalcTextSize(label.c_str()).x<=space ? label.c_str() : compact);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip(caption("%s · Peak %s dBFS","%s · 峰值 %s dBFS"),name,peak.c_str());
        ImGui::ProgressBar(std::clamp(1.F+db(level.rms)/60.F,0.F,1.F),{-1,8*dpi},"");
        float gain = c.gain;
        ImGui::SetNextItemWidth(-1);
        if (ImGui::SliderFloat("##gain",&gain,0,1,"%.2f",ImGuiSliderFlags_AlwaysClamp))
            control(i,"gain",gain,true);
        observe(std::string(buses[i])+".quick");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip(caption("%s gain. Right-click for more controls.",
                                                             "%s增益。按右鍵可顯示更多控制項。"),name);
        if (ImGui::IsItemDeactivatedAfterEdit()) session.edits().endContinuousEdit();
        ImGui::EndGroup();
        if (ImGui::BeginPopupContextItem("##bus")) {
            busMenu(i);
            ImGui::EndPopup();
        }
    }
    ImGui::EndTable();
}
}
