#include "ui/ThemeTokens.hpp"
#include "ui/FileName.hpp"
#include "ui/UiMetrics.hpp"
#include "ui/UiScopes.hpp"
#include "ui/Widgets.hpp"
#include "editor/EditorTheme.hpp"
#include <imgui_internal.h>
#include "ui/Containers.hpp"
#include "ui/UiContext.hpp"
#include <algorithm>
#include <iostream>
#include <cmath>
using namespace azurerender::ui;
void check(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
int main(){try{
    for (const auto* name : {"", "  ", ".", "..", "../P.lua", "a/b.lua", "d:\\P.lua",
                             "Pro:ject", "x\nx", "x.", "name ", "CON", "aux.cs", "COM1.cs",
                             "Lpt9", "LPT².lua", "NUL .lua", ".azure", "x|y"})
        check(!safeFileName(name), "Unsafe filename accepted");
    check(safeFileName("灯光 01.lua", ".lua") && safeFileName("Hero.controller.cs", ".cs"),
          "A localized filename may include spaces and more than one dot");
    check(!safeFileName("Hero.lua.exe", ".lua"), "Template extension must match");
    const auto theme=ThemeTokens::dark();
    const auto luminance=[](ImVec4 c){auto linear=[](float v){return v<=.04045F?v/12.92F:std::pow((v+.055F)/1.055F,2.4F);};return .2126F*linear(c.x)+.7152F*linear(c.y)+.0722F*linear(c.z);};
    const auto readable = [&](ImVec4 foreground, ImVec4 background) {
        return (luminance(foreground)+.05F)/(luminance(background)+.05F)>=4.5F;
    };
    for(auto background:{theme.recessed,theme.surface,theme.control})
        check(readable(theme.muted,background),"Secondary text remains readable on resting surfaces");
    for(auto background:{theme.hover,theme.selected,theme.selectedHover})
        check(readable(theme.text,background),"Interactive text remains readable on hover and selection");
    for(auto background:{theme.accent,theme.danger,theme.dangerHover})
        check(readable(theme.primaryText,background),"Action labels and selected checkboxes remain readable");
    for(float scale:{.75F,1.F,1.5F,2.F,3.F}){
        const auto metrics=UiMetrics::fromScale(scale);
        check(metrics.controlHeight==22*scale && metrics.spacing==6*scale && metrics.padding==6*scale &&
              metrics.menuHeight==24*scale && metrics.toolbarHeight==32*scale && metrics.statusHeight==22*scale,
              "Studio metrics share one scale");
    }
    bool bad=false;try{UiMetrics::fromScale(NAN);}catch(const std::exception&){bad=true;}
    check(bad,"Nonfinite scale rejection");
    ImGui::CreateContext();auto& io=ImGui::GetIO();io.DisplaySize={1280,720};io.DeltaTime=1/60.F;io.IniFilename=nullptr;
    azurerender::EditorTheme::apply(2);
    const int hooks = GImGui->Hooks.Size;
    check(ImGui::GetStyle().FramePadding.y == 6 && ImGui::GetStyle().ScrollbarSize == 22,
          "Theme density scales with DPI");
    azurerender::EditorTheme::apply(1);
    check(GImGui->Hooks.Size == hooks, "DPI changes keep a single density callback per context");
    const auto& style = ImGui::GetStyle();
    const auto same = [](ImVec4 a, ImVec4 b) { return ImGui::ColorConvertFloat4ToU32(a) == ImGui::ColorConvertFloat4ToU32(b); };
    const auto* palette = style.Colors;
    check(same(palette[ImGuiCol_WindowBg], theme.surface) && same(palette[ImGuiCol_DockingEmptyBg], theme.recessed) &&
          same(palette[ImGuiCol_FrameBg], theme.recessed) && same(palette[ImGuiCol_Header], theme.control) &&
          same(palette[ImGuiCol_Button], theme.control) && same(palette[ImGuiCol_ButtonHovered], theme.hover) &&
          same(palette[ImGuiCol_Border], theme.border), "Surface, regions and recessed fields");
    check(same(palette[ImGuiCol_CheckMark], theme.primaryText) &&
          same(palette[ImGuiCol_CheckboxSelectedBg], theme.accent), "Selected checkbox contrast");
    check(same(palette[ImGuiCol_Tab], theme.recessed) && same(palette[ImGuiCol_TabDimmed], theme.recessed) &&
          same(palette[ImGuiCol_TabSelected], theme.surface) && same(palette[ImGuiCol_TabDimmedSelected], theme.surface) &&
          same(palette[ImGuiCol_TabSelectedOverline], theme.accent), "Integrated dock tabs");
    check(style.FrameBorderSize == 0 && style.FramePadding.x == 6 && style.FramePadding.y == 3 &&
          style.WindowPadding.x == 6 && style.WindowPadding.y == 6 && style.ItemSpacing.x == 6 &&
          style.ItemSpacing.y == 4 && style.ItemInnerSpacing.x == 4 && style.ItemInnerSpacing.y == 4 &&
          style.FrameRounding == 3 && style.WindowRounding == 4 && style.PopupRounding == 4 &&
          style.GrabRounding == 2 && style.TabRounding == 3 && style.ScrollbarSize == 11,
          "Reapplying the theme does not accumulate DPI scale");
    unsigned char* pixels=nullptr;int width=0,height=0;io.Fonts->GetTexDataAsRGBA32(&pixels,&width,&height);
    io.Fonts->SetTexID(1);
    ImGui::GetStyle().FramePadding = {8,7};
    ImGui::GetStyle().WindowPadding = {8,8};
    ImGui::GetStyle().ScrollbarSize = 14;
    ImGui::NewFrame();
    check(ImGui::GetFrameHeight() == 20 && style.FramePadding.x == 6 && style.WindowPadding.y == 6 &&
          style.ScrollbarSize == 11, "NewFrame restores the theme before measuring tabs and tools");
    ImGui::Begin("UI foundation");
    const auto colors=GImGui->ColorStack.Size,variables=GImGui->StyleVarStack.Size,ids=ImGui::GetCurrentWindow()->IDStack.Size;
    const auto earlyExit=[](){ScopedId id("early");ScopedStyle style;style.color(ImGuiCol_Button,{1,0,0,1}).variable(ImGuiStyleVar_FrameRounding,8.F);ScopedDisabled disabled(true);return;};
    earlyExit();
    check(GImGui->ColorStack.Size==colors&&GImGui->StyleVarStack.Size==variables&&ImGui::GetCurrentWindow()->IDStack.Size==ids,"Early exit restores all stacks");
    check((ImGui::GetCurrentContext()->CurrentItemFlags&ImGuiItemFlags_Disabled)==0,"Disabled scope restored");
    ButtonOptions disabled;disabled.disabled=true;disabled.selected=true;disabled.tooltip="Unavailable";
    check(!button("Disabled",disabled),"Disabled control cannot execute");
    ButtonOptions selected;selected.selected=true;selected.variant=ButtonVariant::Toolbar;button("Selected",selected);
    check(GImGui->ColorStack.Size==colors&&GImGui->StyleVarStack.Size==variables,"Widget restores semantic style");
    const auto stack=GImGui->CurrentWindowStack.Size;
    {ChildScope child("scoped child",{100,50});}
    check(GImGui->CurrentWindowStack.Size==stack,"Child scope restores parent window");
    UiContext context;check(context.titleFont()==ImGui::GetFont(),"Missing title font uses active host font");
    ImGui::End();ImGui::Render();
    // Inspect actual submitted geometry on hover, press and release.
    ImGui::GetStyle().FrameBorderSize = 1;
    selected.size = {150, 32};
    for (int step = 0; step < 4; ++step) {
        io.AddMousePosEvent(490, 90);
        if (step == 2 || step == 3) io.AddMouseButtonEvent(0, step == 2);
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({400, 72});
        ImGui::SetNextWindowSize({240, 90});
        ImGui::Begin("Selection", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
        auto& vertices = ImGui::GetWindowDrawList()->VtxBuffer;
        const auto start = vertices.Size;
        const bool clicked = button("Selection", selected);
        if (step > 0) {
            const auto contains = [&](ImVec4 color) {
                return std::any_of(vertices.begin() + start, vertices.end(), [&](const ImDrawVert& v) {
                    return v.col == ImGui::GetColorU32(color);
                });
            };
            check(ImGui::IsItemHovered() && clicked == (step == 3), "Selected button interaction failed");
            check(contains(step == 2 ? theme.selected : theme.selectedHover) && !contains(theme.accent) &&
                  !contains(theme.border), "Selected toolbar button has a filled state and no outline");
            check(ImGui::GetStyle().FrameBorderSize == 1, "Button restores its host's border override");
        }
        ImGui::End();
        ImGui::Render();
    }
    ImGui::DestroyContext();std::cout<<"UI tokens, metrics, selected hover and scopes passed\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';if(ImGui::GetCurrentContext())ImGui::DestroyContext();return 1;}}
