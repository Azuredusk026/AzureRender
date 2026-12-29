#pragma once
#ifdef AZURERENDER_HAS_IMGUI
#include "ui/Widgets.hpp"
#include <algorithm>
#include <string>

namespace azurerender::story {
// A separate text draw keeps user-authored ## and % out of ImGui's label
// parser. The clipper only instantiates rows inside the visible viewport.
inline bool listItem(int id,bool active,const std::string& main,const std::string& detail,float dpi) {
    const auto theme=ui::ThemeTokens::dark();
    ImGui::PushID(id);
    const auto p=ImGui::GetCursorScreenPos();
    const float line=ImGui::GetTextLineHeightWithSpacing();
    const bool chosen=ImGui::Selectable("##row",active,0,{0,2*line+10*dpi});
    auto* draw=ImGui::GetWindowDrawList();
    const auto put=[&](const std::string& label,const ImVec4& color,float top) {
        const auto end=label.find_first_of("\r\n");
        draw->AddText({p.x+8*dpi,p.y+5*dpi+top},ImGui::GetColorU32(color),
                      label.data(),label.data()+std::min(label.size(),end));
    };
    put(main,active ? theme.accent : theme.text,0);
    put(detail,theme.muted,line);
    ImGui::PopID();
    return chosen;
}

inline float itemPitch(float dpi) {
    return 2*ImGui::GetTextLineHeightWithSpacing()+10*dpi+ImGui::GetStyle().ItemSpacing.y;
}

} // namespace azurerender::story
#endif
