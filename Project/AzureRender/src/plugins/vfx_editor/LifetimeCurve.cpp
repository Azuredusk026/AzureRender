#include "LifetimeCurve.hpp"
#include "ui/Widgets.hpp"
#include "ui/localization/Localization.hpp"
#include <algorithm>
#include <cmath>

namespace azurerender::vfx_editor {
namespace {
ImU32 tint(const Key& key) {
    const auto& c = key.color;
    return ImGui::ColorConvertFloat4ToU32({c[0],c[1],c[2],c[3]});
}
}

bool CurveEditor::draw(const EditorPanelUi& view, bool wide) {
    const float d = view.dpi;
    const float width = std::max(100.F,ImGui::GetContentRegionAvail().x);
    auto& keys = draft.keys;
    index = std::min(index,keys.size()-1);
    bool commit = false;
    ImGui::TextDisabled("%s",ui::tr("Size / RGBA     0% - 100%"));
    const auto pos = ImGui::GetCursorScreenPos();
    const float x = pos.x+9*d, top = pos.y+10*d, w = width-18*d, h = 84*d;
    ImGui::InvisibleButton("##curve",{width,h+40*d});
    view.observe("vfx.curve");
    auto* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled({x-9*d,top-10*d},{x+w+9*d,top+h+30*d},ImGui::GetColorU32(ImGuiCol_FrameBg),4*d);
    for (int i=0; i<=4; ++i) {
        const float f = float(i)*.25F;
        draw->AddLine({x+w*f,top},{x+w*f,top+h},ImGui::GetColorU32(ImGuiCol_Border));
        draw->AddLine({x,top+h*f},{x+w,top+h*f},ImGui::GetColorU32(ImGuiCol_Border));
    }
    float maximum = 2.F;
    for (const auto& key : keys) maximum = std::max(maximum,key.size);
    const auto point = [&](const Key& key){return ImVec2(x+w*key.time,top+h*(1-key.size/maximum));};
    const auto mouse = ImGui::GetIO().MousePos;
    if (ImGui::IsItemActivated()) {
        float distance = 16*d;
        moved = drag = false;
        for (std::size_t i=0; i<keys.size(); ++i) {
            const auto p = point(keys[i]);
            const auto delta = std::hypot(p.x-mouse.x,p.y-mouse.y);
            if (delta<distance) { index=i; distance=delta; drag=true; }
        }
    }
    auto& selected = keys[index];
    const bool inner = index && index+1<keys.size();
    if (drag && ImGui::IsItemActive() && ImGui::IsMouseDragging(0)) {
        moved = true;
        if (inner && keys[index+1].time-keys[index-1].time>.002F)
            selected.time = std::clamp((mouse.x-x)/w,keys[index-1].time+.001F,keys[index+1].time-.001F);
        selected.size = maximum*std::clamp(1-(mouse.y-top)/h,0.F,1.F);
    }
    if (ImGui::IsItemDeactivated()) { commit=moved; moved=drag=false; }
    const auto accent = ImGui::GetColorU32(ImGuiCol_SliderGrabActive);
    for (std::size_t i=0; i<keys.size(); ++i) {
        const auto p = point(keys[i]);
        if (i) {
            const auto a = point(keys[i-1]);
            draw->AddRectFilledMultiColor({a.x,top+h+10*d},{p.x,top+h+24*d},
                tint(keys[i-1]),tint(keys[i]),tint(keys[i]),tint(keys[i-1]));
            draw->AddLine(a,p,accent,2*d);
        }
        draw->AddCircleFilled(p,(i==index?6:4)*d,ImGui::GetColorU32(ImGuiCol_Text));
        draw->AddCircleFilled(p,(i==index?4:3)*d,tint(keys[i]));
        view.observeRect("vfx.key."+std::to_string(i),{p.x-6*d,p.y-6*d,12*d,12*d});
    }
    if (wide) ImGui::TableNextColumn();
    if (ui::button(ui::tr("Add Key"),{ui::ButtonVariant::Default,false,keys.size()>=16})) {
        const auto i = std::min(index,keys.size()-2);
        auto value = draft.sample((keys[i].time+keys[i+1].time)*.5F);
        keys.insert(keys.begin()+i+1,value);
        index=i+1;
        return true;
    }
    view.observe("vfx.insert");
    ImGui::SameLine();
    if (ui::button(ui::tr("Delete"),{ui::ButtonVariant::Default,false,!inner})) {
        keys.erase(keys.begin()+index);
        --index;
        return true;
    }
    view.observe("vfx.delete");
    ImGui::SameLine();
    ImGui::Text("%.1f%%",selected.time*100);
    ImGui::SetNextItemWidth(-52*d);
    ImGui::DragFloat(ui::tr("Size"),&selected.size,.01F,0,8,"%.3f",ImGuiSliderFlags_AlwaysClamp);
    view.observe("vfx.key-size");
    commit |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SetNextItemWidth(-52*d);
    ImGui::ColorEdit4(ui::tr("Color"),selected.color.data(),ImGuiColorEditFlags_Float|ImGuiColorEditFlags_AlphaBar);
    view.observe("vfx.key-color");
    return commit || ImGui::IsItemDeactivatedAfterEdit();
}

bool CurveEditor::layout(const EditorPanelUi& view, bool wide) {
    int shape = draft.geometry=="quad" ? 0 : 1;
    if (ui::combo(ui::tr("Geometry"),&shape,"Quad\0Octahedron\0")) draft.geometry = shape ? "octahedron" : "quad";
    view.observe("vfx.geometry");
    ImGui::InputInt(ui::tr("Slots"),&draft.slots);
    ImGui::InputInt(ui::tr("Frames"),&draft.frames);
    if (wide) ImGui::TableNextColumn();
    ui::inputText(ui::tr("Atlas"),texture);
    view.observe("vfx.texture");
    ImGui::InputInt(ui::tr("Columns"),&draft.columns);
    ImGui::InputInt(ui::tr("Rows"),&draft.rows);
    if (wide) ImGui::TableNextColumn();
    ImGui::TextWrapped("%s",ui::tr("Leave the atlas empty for a white texture. Match the grid to the frame count."));
    const bool apply = ui::button(ui::tr("Apply Pool"),{ui::ButtonVariant::Primary});
    view.observe("vfx.apply-pool");
    if (apply) draft.texture = texture;
    return apply;
}
}
