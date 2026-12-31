#pragma once
#include <imgui.h>
namespace azurerender::ui {
struct ThemeTokens {
    static ImVec4 axis(int index) {
        const ImVec4 colors[]={{.70F,.18F,.18F,1},{.18F,.55F,.25F,1},{.18F,.36F,.70F,1}};
        return colors[index];
    }
    ImVec4 text, muted, surface, recessed, border, control, hover, accent, selected, selectedHover, error, success, warning;
    static ThemeTokens dark() {
        auto rgb=[](int r,int g,int b){return ImVec4(r/255.F,g/255.F,b/255.F,1);};
        return {rgb(233,236,242),rgb(177,184,195),rgb(30,32,36),rgb(22,24,28),rgb(57,61,69),
            rgb(43,46,52),rgb(55,60,68),rgb(112,183,255),rgb(42,65,92),rgb(53,83,117),
            rgb(242,133,133),rgb(121,201,154),rgb(232,187,107)};
    }
};
}
