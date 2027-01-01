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
    ImVec4 toolbar       = rgb(30, 32, 37);
    ImVec4 divider       = rgb(56, 60, 69);
    ImVec4 accentHover   = rgb(54, 124, 198);
    ImVec4 primaryText   = rgb(244, 247, 251);
    ImVec4 selectedText  = rgb(207, 229, 255);
    ImVec4 danger        = rgb(159, 55, 62);
    ImVec4 dangerHover   = rgb(179, 67, 72);

    static constexpr ThemeTokens dark() { return {}; }

    static ImVec4 axis(int index) {
        const ImVec4 colors[]={{.70F,.18F,.18F,1},{.18F,.55F,.25F,1},{.18F,.36F,.70F,1}};
        return colors[index];
    }
};
}
