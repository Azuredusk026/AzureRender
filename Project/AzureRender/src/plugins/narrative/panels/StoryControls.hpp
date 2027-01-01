#pragma once

#include "StoryLabels.hpp"
#include "ui/UiScopes.hpp"
#include "ui/Widgets.hpp"

namespace azurerender::story {
inline void hint(const char* text) {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s",text);
}

inline void dropdownIndicator(const char* popup,float dpi,float menuHeight,float leadingWidth=0.F) {
    const auto edge=ImGui::GetItemRectMax();
    const float x=edge.x-10*dpi,y=(edge.y+ImGui::GetItemRectMin().y)*.5F;
    ImGui::GetWindowDrawList()->AddTriangleFilled({x-3*dpi,y-2*dpi},{x+3*dpi,y-2*dpi},
                                                  {x,y+2*dpi},ImGui::GetColorU32(ImGuiCol_Text));
    if (!ImGui::IsPopupOpen(popup)) return;
    // Anchor the menu to the full trigger, including the main half of Play.
    // A popup opened at the mouse position would obscure the adjacent search field.
    const auto start=ImGui::GetItemRectMin();
    const auto* viewport=ImGui::GetWindowViewport();
    const bool right=start.x-leadingWidth>viewport->GetWorkCenter().x;
    const bool above=edge.y+2*dpi+menuHeight>viewport->WorkPos.y+viewport->WorkSize.y &&
                     start.y>viewport->GetWorkCenter().y;
    ImGui::SetNextWindowPos({right ? edge.x : start.x-leadingWidth,above ? start.y-2*dpi : edge.y+2*dpi},
                            ImGuiCond_Appearing,{right ? 1.F : 0.F,above ? 1.F : 0.F});
}

// Use the same label ratio for node, stage and keyframe fields. The surrounding
// panel owns scrolling and the draft. Only ImGui layout state lives here.
class PropertyTable {
public:
    explicit PropertyTable(const char* id)
        : visible_(ImGui::BeginTable(id,2,ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings)) {
        if (!visible_) return;
        ImGui::TableSetupColumn("##label",ImGuiTableColumnFlags_WidthStretch,.32F);
        ImGui::TableSetupColumn("##control",ImGuiTableColumnFlags_WidthStretch,.68F);
    }
    PropertyTable(const PropertyTable&)=delete;
    PropertyTable& operator=(const PropertyTable&)=delete;
    ~PropertyTable() { if (visible_) ImGui::EndTable(); }
    explicit operator bool() const { return visible_; }

    template<class Draw> void row(const char* title,Draw draw) const {
        row(title,[]{},draw);
    }
    template<class Observe,class Draw> void row(const char* title,Observe observe,Draw draw) const {
        if (!visible_) return;
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::AlignTextToFramePadding();
        ImGui::TextWrapped("%s",title);
        observe();
        ImGui::TableSetColumnIndex(1);
        ui::ScopedId field(title);
        ImGui::SetNextItemWidth(-1);
        draw();
    }
private:
    bool visible_;
};
} // namespace azurerender::story
