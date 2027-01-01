#include "MixerPanel.hpp"
#include "editor/EditorSession.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace azurerender::audio_mixer {
namespace {
float db(float value) { return 20.F*std::log10(std::max(1.e-6F,value)); }
std::string reading(float gain) {
    if (gain < 1.e-6F) return "-inf";
    char text[32];
    std::snprintf(text,sizeof text,"%.1f",db(gain));
    return text;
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
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",ui::tr("Post-fader peak and RMS in dBFS. The line shows peak hold."));
}

void PanelFrame::busMenu(std::size_t bus) {
    const auto& settings = mixer.deck.settings();
    const bool solo = bus && settings.solo==bus;
    const bool muted = settings.channels[bus].muted;
    const auto id = std::string(buses[bus])+".context.";
    ImGui::TextDisabled("%s",ui::tr(buses[bus]));
    ImGui::Separator();
    if (ImGui::MenuItem(ui::tr("Reset Bus"))) run("mixer.reset",{{"bus",buses[bus]}});
    observe(id+"reset");
    if (ImGui::MenuItem(ui::tr("Mute"),nullptr,muted)) control(bus,"muted",!muted);
    observe(id+"mute");
    if (ImGui::MenuItem(ui::tr("Solo"),nullptr,solo,bus!=0)) control(bus,"solo",!solo);
    observe(id+"solo");
    ui::disabledHint(!bus,ui::tr("Solo is available on individual buses. Master controls the entire mix."));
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
        if (button(buses[bus],key+"select",ui::ButtonVariant::Toolbar,false,selected,width)) state.route = bus;
    } else {
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(theme.accent,"%s",ui::tr("Master   /   OUT"));
        observe(key+"select");
    }
    ImGui::TextColored(channel.muted ? theme.error : solo ? theme.warning : theme.muted,"%s   %u",
        ui::tr(channel.muted ? "Muted" : suppressed ? "Off" : solo ? "Solo" : "Voices"),static_cast<unsigned>(count));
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
    ImGui::TextDisabled("%s",ui::tr("Peak"));
    ImGui::SameLine(left+fader+17*dpi+(groupWidth-fader-56*dpi)*.5F);
    ImGui::TextDisabled("%s",ui::tr("RMS"));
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
    if (ImGui::IsItemHovered()) ImGui::SetTooltip(ui::tr("Gain %.3f    %s dB"),gain,reading(gain).c_str());
    ImGui::SameLine(0,12*dpi);
    meters(level,h,groupWidth-fader-12*dpi);
    observe(key+"meters");
    ImGui::TextColored(level.peak>=1 ? theme.error : theme.text,ui::tr("Peak   %s dBFS"),reading(level.peak).c_str());
    ImGui::TextDisabled(ui::tr("RMS    %s dBFS"),reading(level.rms).c_str());
    using Style = ui::ButtonVariant;
    if (button("Mute",key+"mute",channel.muted ? Style::Danger : Style::Default,false,false,half))
        control(bus,"muted",!channel.muted);
    ImGui::SameLine();
    if (bus) {
        if (button("Solo",key+"solo",solo ? Style::Primary : Style::Default,false,false,half))
            control(bus,"solo",!solo);
    } else if (button("Clear",key+"clear",Style::Default,!settings.solo,false,half))
        control(settings.solo,"solo",false);
    ImGui::Separator();
    const auto field = [&](const char* label) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(ui::tr(label));
        ImGui::SameLine(45*dpi);
        ImGui::SetNextItemWidth(-1);
    };
    const auto end = [&](const char* name) {
        observe(key+name);
        if (ImGui::IsItemDeactivatedAfterEdit()) session.edits().endContinuousEdit();
    };
    field("Gain");
    if (ImGui::DragFloat("##fine",&gain,.005F,0,1,"%.3f",ImGuiSliderFlags_AlwaysClamp))
        control(bus,"gain",gain,true);
    end("gain");
    field("Pitch");
    float pitch = channel.pitch;
    if (ImGui::DragFloat("##pitch",&pitch,.01F,.25F,4.F,"%.2f x",ImGuiSliderFlags_AlwaysClamp))
        control(bus,"pitch",pitch,true);
    end("pitch");
    const auto cutoff = [&](const char* label,const char* id,int hz) {
        field(label);
        if (ImGui::DragInt(id,&hz,10.F,0,20000,"%d Hz",ImGuiSliderFlags_AlwaysClamp)) control(bus,id+2,hz,true);
        end(id+2);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",ui::tr("0 Hz bypasses the filter. Ctrl-click to enter a frequency."));
    };
    cutoff("LPF","##lowPassHz",static_cast<int>(channel.lowPassHz));
    cutoff("HPF","##highPassHz",static_cast<int>(channel.highPassHz));
}

void PanelFrame::compact() {
    if (!ImGui::BeginTable("##quick",7,ImGuiTableFlags_BordersInnerV|ImGuiTableFlags_SizingStretchSame)) return;
    ImGui::TableNextRow();
    for (std::size_t i=0; i<buses.size(); ++i) {
        ImGui::TableNextColumn();
        ImGui::PushID(static_cast<int>(i));
        ImGui::BeginGroup();
        const auto& level = mixer.deck.levels()[i];
        const auto& c = mixer.deck.settings().channels[i];
        ImGui::TextColored(c.muted ? theme.error : theme.text,"%s  %s",ui::tr(buses[i]),reading(level.peak).c_str());
        ImGui::ProgressBar(std::clamp(1.F+db(level.rms)/60.F,0.F,1.F),{-1,8*dpi},"");
        float gain = c.gain;
        ImGui::SetNextItemWidth(-1);
        if (ImGui::SliderFloat("##gain",&gain,0,1,"%.2f",ImGuiSliderFlags_AlwaysClamp))
            control(i,"gain",gain,true);
        observe(std::string(buses[i])+".quick");
        if (ImGui::IsItemDeactivatedAfterEdit()) session.edits().endContinuousEdit();
        ImGui::EndGroup();
        if (ImGui::BeginPopupContextItem("##bus")) {
            busMenu(i);
            ImGui::EndPopup();
        }
        ImGui::PopID();
    }
    ImGui::EndTable();
}
}
