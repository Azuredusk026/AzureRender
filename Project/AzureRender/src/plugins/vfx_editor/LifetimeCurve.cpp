#include "LifetimeCurve.hpp"
#include "ParticleWidgets.hpp"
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
    ImGui::TextDisabled("%s",caption("Size and Color over Lifetime", "壽命內的大小和顏色"));
    const auto pos = ImGui::GetCursorScreenPos();
    const float x = pos.x+9*d, top = pos.y+10*d, w = width-18*d, h = 84*d;
    ImGui::InvisibleButton("##curve",{width,h+40*d});
    view.observe("vfx.curve");
    if (!ImGui::IsItemActive())
        hint(caption("Drag a key to change its size and time. Endpoints have fixed times.",
                     "拖曳關鍵影格以調整大小和時間。首尾時間固定。"));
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
    const auto* add = caption("Add Key", "新增關鍵影格");
    const auto* remove = caption("Delete Key", "刪除關鍵影格");
    const auto* addTip = keys.size() >= 16 ? caption("A curve supports up to 16 keys.", "每條曲線最多包含 16 個關鍵影格。") :
        caption("Insert a key between the selected key and its neighbor.", "在所選關鍵影格和相鄰影格之間插入新影格。");
    const auto* removeTip = inner ? caption("Remove the selected key.", "移除所選的關鍵影格。") :
        caption("Select a key between the endpoints.", "請選取首尾之間的關鍵影格。");
    if (ui::button(add,{ui::ButtonVariant::Default,false,keys.size()>=16,addTip})) {
        const auto i = std::min(index,keys.size()-2);
        auto value = draft.sample((keys[i].time+keys[i+1].time)*.5F);
        keys.insert(keys.begin()+i+1,value);
        index=i+1;
        return true;
    }
    view.observe("vfx.insert");
    ui::nextToolbarItem(ui::buttonWidth(remove));
    if (ui::button(remove,{ui::ButtonVariant::Default,false,!inner,removeTip})) {
        keys.erase(keys.begin()+index);
        --index;
        return true;
    }
    view.observe("vfx.delete");
    property(view,"key-time",caption("Key Time","影格時間"),[&] {
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%.1f%%",selected.time*100);
    },caption("Position within each particle's lifetime.", "關鍵影格在粒子壽命中的相對位置。"));
    property(view,"key-size",caption("Size","大小"),[&] {
        ImGui::DragFloat("##size",&selected.size,.01F,0,8,"%.3f",ImGuiSliderFlags_AlwaysClamp);
        commit |= ImGui::IsItemDeactivatedAfterEdit();
    });
    property(view,"key-color",caption("Color","顏色"),[&] {
        ImGui::ColorEdit4("##color",selected.color.data(),
                          ImGuiColorEditFlags_Float|ImGuiColorEditFlags_AlphaBar|ImGuiColorEditFlags_DisplayHex);
        commit |= ImGui::IsItemDeactivatedAfterEdit();
    },caption("Set the color and opacity at the selected key.", "調整所選關鍵影格的顏色和不透明度。"));
    return commit;
}

bool CurveEditor::layout(const EditorPanelUi& view, bool wide) {
    property(view,"geometry",ui::tr("Geometry"),[&] {
        int shape = draft.geometry=="quad" ? 0 : 1;
        const char* shapes[] = {caption("Quad","四邊形"),caption("Octahedron","八面體")};
        if (ImGui::Combo("##shape",&shape,shapes,2)) draft.geometry = shape ? "octahedron" : "quad";
    },caption("Choose the mesh used by each particle.", "選取每個粒子使用的網格。"));
    const auto number = [&](const char* field, const char* label, int& value, const char* tip) {
        property(view,field,label,[&] { ImGui::InputInt("##value",&value); },tip);
    };
    number("slots",caption("Capacity","容量"),draft.slots,
           caption("Maximum number of simultaneous particles.","可同時存在的粒子數上限。"));
    number("frames",caption("Frames","影格數"),draft.frames,
           caption("Number of lifetime frames stored per particle.","每個粒子儲存的壽命影格數。"));
    if (wide) ImGui::TableNextColumn();
    property(view,"texture",caption("Atlas","圖集"),[&] {
        ui::inputText("##texture",texture);
    },caption("Enter a project texture path or asset ID.","輸入專案貼圖路徑或資產識別碼。"));
    number("columns",caption("Columns","欄數"),draft.columns,caption("Atlas columns.","圖集的欄數。"));
    number("rows",caption("Rows","列數"),draft.rows,caption("Atlas rows.","圖集的列數。"));
    if (wide) ImGui::TableNextColumn();
    ImGui::TextWrapped("%s",caption("Leave the atlas empty for a white texture. Match the grid to the frame count.",
                                    "圖集留空時使用白色貼圖。請讓格數符合影格數。"));
    const bool apply = ui::button(caption("Apply Pool","套用粒子池"),{ui::ButtonVariant::Default,false,false,
        caption("Build and assign the particle pool using these settings.","使用這些設定建立並指定粒子池。")});
    view.observe("vfx.apply-pool");
    if (apply) draft.texture = texture;
    return apply;
}
} // namespace azurerender::vfx_editor
