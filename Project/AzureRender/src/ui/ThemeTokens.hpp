#pragma once
#include <imgui.h>

namespace azurerender::ui {
struct ThemeTokens {
    static constexpr ImVec4 rgb(int r, int g, int b) {
        return {r / 255.F, g / 255.F, b / 255.F, 1.F};
    }

    ImVec4 text          = rgb(228, 231, 236);
    ImVec4 muted         = rgb(150, 157, 168);
    ImVec4 surface       = rgb(36, 38, 43);
    ImVec4 recessed      = rgb(24, 26, 30);
    ImVec4 border        = rgb(20, 22, 25);
    ImVec4 control       = rgb(47, 50, 57);
    ImVec4 hover         = rgb(58, 62, 71);
    ImVec4 accent        = rgb(43, 108, 176);
    ImVec4 selected      = rgb(39, 67, 97);
    ImVec4 selectedHover = rgb(47, 81, 117);
    ImVec4 error         = rgb(242, 133, 133);
    ImVec4 success       = rgb(121, 201, 154);
    ImVec4 warning       = rgb(232, 187, 107);

    // Foregrounds and action fills are separate roles, including destructive actions.
    ImVec4 toolbar       = rgb(29, 31, 36);
    ImVec4 toolbarEdge   = rgb(18, 20, 24);
    ImVec4 fieldBorder   = {1, 1, 1, .10F};
    ImVec4 fieldHover    = {1, 1, 1, .18F};
    ImVec4 divider       = rgb(56, 60, 69);
    ImVec4 accentHover   = rgb(54, 124, 198);
    ImVec4 primaryText   = rgb(255, 255, 255);
    ImVec4 selectedText  = rgb(207, 229, 255);
    ImVec4 danger        = rgb(159, 55, 62);
    ImVec4 dangerHover   = rgb(179, 67, 72);

    static constexpr ThemeTokens dark() { return {}; }

    constexpr ImVec4 fieldStroke(bool hovered, bool focused) const {
        return focused ? accent : hovered ? fieldHover : fieldBorder;
    }

    static constexpr ImVec4 axis(int index) {
        constexpr ImVec4 colors[] = {rgb(196, 77, 77), rgb(79, 163, 98), rgb(74, 131, 196)};
        return colors[index];
    }
};
}
