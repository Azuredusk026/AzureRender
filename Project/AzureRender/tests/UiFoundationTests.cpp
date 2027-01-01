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
#include <cstdio>
#include <iostream>
#include <cmath>
using namespace azurerender::ui;
void check(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}

void checkFieldFrames() {
    auto& io = ImGui::GetIO();
    const auto theme = ThemeTokens::dark();
    ImGuiTextFilter filter;
    std::string value = "Value";
    bool checked = true, unchecked = false;
    float scalar = 1;
    int choice = 0;
    for (int step = 0; step < 4; ++step) {
        io.AddMousePosEvent(step ? 95.F : 600.F, 66);
        if (step == 2 || step == 3) io.AddMouseButtonEvent(0, step == 2);
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({40, 50});
        ImGui::SetNextWindowSize({300, 290});
        ImGui::Begin("Fields", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
        auto& vertices = ImGui::GetWindowDrawList()->VtxBuffer;
        int start = vertices.Size;
        const auto contains = [&](ImVec4 color) {
            return std::any_of(vertices.begin() + start, vertices.end(), [&](const ImDrawVert& v) {
                return v.col == ImGui::GetColorU32(color);
            });
        };
        const int initial = GImGui->StyleVarStack.Size;
        searchField("##query", "Search", filter);
        check(contains(theme.recessed), "Search uses a recessed fill");
        const auto expected = step >= 2 ? theme.accent : step == 1 ? theme.fieldHover : theme.fieldBorder;
        if (!contains(expected)) {
            std::cerr << "Search frame " << step << " hovered=" << ImGui::IsItemHovered()
                      << " active=" << ImGui::IsItemActive() << " focused=" << ImGui::IsItemFocused()
                      << " border=" << contains(theme.fieldBorder) << " hover=" << contains(theme.fieldHover)
                      << " accent=" << contains(theme.accent) << '\n';
            throw std::runtime_error("Search outline must follow the actual hover and focus states");
        }
        start = vertices.Size;
        inputText("##text", value);
        check(contains(theme.fieldBorder), "Text field outline");
        start = vertices.Size;
        inputTextMultiline("##notes", value, {0, 44});
        check(contains(theme.fieldBorder), "Multiline editor outline");
        start = vertices.Size;
        {
            FieldFrame frame;
            ImGui::DragFloat("##number", &scalar);
        }
        check(contains(theme.fieldBorder), "Draggable scalar outline");
        start = vertices.Size;
        combo("##combo", &choice, "One\0Two\0");
        check(contains(theme.fieldBorder), "Combo outline");
        start = vertices.Size;
        checkbox("Enabled##unchecked", &unchecked);
        check(contains(theme.recessed) && contains(theme.fieldBorder), "Unchecked control stays visible");
        // Rounded line vertices include the texture's antialiasing fringe.
        // Compare both strokes in the same frame, independently of that fringe.
        const auto outlineRight = [&] {
            float right = 0;
            for (int i = start; i < vertices.Size; ++i)
                if (vertices[i].col == ImGui::GetColorU32(theme.fieldBorder))
                    right = std::max(right, vertices[i].pos.x - ImGui::GetItemRectMin().x);
            return right;
        };
        const float labelled = outlineRight();
        check(labelled < ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x,
              "Checkbox border reaches the caption");
        start = vertices.Size;
        checkbox("##checked", &checked);
        check(contains(theme.accent) && contains(theme.primaryText), "Checked control uses white on blue");
        check(std::abs(labelled - outlineRight()) < .01F, "Adding a clickable label must not stretch the outline");
        start = vertices.Size;
        button("Action");
        button("Ghost", {ButtonVariant::Toolbar});
        check(!contains(theme.fieldBorder), "Action and toolbar buttons do not inherit the field outline");
        const auto label = ImGui::GetCursorScreenPos();
        const float available = ImGui::GetContentRegionAvail().x;
        propertyRow("A long property name that must stay on one line", UiMetrics::fromScale(1), [&] {
            inputText("##property", value);
        });
        const auto field = ImGui::GetItemRectMin();
        check(field.y == label.y && std::abs(field.x - label.x - available * .34F) <= 1,
              "A clipped label leaves its field on the same baseline at 34 percent");
        check(GImGui->StyleVarStack.Size == initial, "Field rendering restores style scopes");
        ImGui::End();
        ImGui::Render();
    }
}

int main(){try{
    for (const auto* name : {"", "  ", ".", "..", "../P.lua", "a/b.lua", "d:\\P.lua",
                             "Pro:ject", "x\nx", "x.", "name ", "CON", "aux.cs", "COM1.cs",
                             "Lpt9", "LPT².lua", "NUL .lua", ".azure", "x|y"})
        check(!safeFileName(name), "Unsafe filename accepted");
    check(safeFileName("灯光 01.lua", ".lua") && safeFileName("Hero.controller.cs", ".cs"),
          "A localized filename may include spaces and more than one dot");
    check(!safeFileName("Hero.lua.exe", ".lua"), "Template extension must match");
    const auto theme=ThemeTokens::dark();
    check(ImGui::ColorConvertFloat4ToU32(theme.toolbar) == IM_COL32(29,31,36,255) &&
          ImGui::ColorConvertFloat4ToU32(theme.toolbarEdge) == IM_COL32(18,20,24,255) &&
          ImGui::ColorConvertFloat4ToU32(theme.accent) == IM_COL32(43,108,176,255) &&
          ImGui::ColorConvertFloat4ToU32(theme.primaryText) == IM_COL32_WHITE,
          "Studio bar and action colors");
    check(theme.fieldBorder.w == .10F && theme.fieldHover.w == .18F &&
          theme.fieldStroke(true,true).x == theme.accent.x, "Field outline contrast and active precedence");
    check(ImGui::ColorConvertFloat4ToU32(ThemeTokens::axis(0)) == IM_COL32(196,77,77,255) &&
          ImGui::ColorConvertFloat4ToU32(ThemeTokens::axis(1)) == IM_COL32(79,163,98,255) &&
          ImGui::ColorConvertFloat4ToU32(ThemeTokens::axis(2)) == IM_COL32(74,131,196,255),
          "Vector accent stripes");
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
              metrics.menuHeight==28*scale && metrics.toolbarHeight==38*scale && metrics.statusHeight==24*scale &&
              metrics.componentInset == 8*scale && metrics.componentGap == 6*scale && metrics.axisStripe == 2.5F*scale,
              "Studio metrics share one scale");
    }
    bool bad=false;try{UiMetrics::fromScale(NAN);}catch(const std::exception&){bad=true;}
    check(bad,"Nonfinite scale rejection");
    pushBoldFont(); popBoldFont();
    ImGui::CreateContext();auto& io=ImGui::GetIO();io.DisplaySize={1280,720};io.DeltaTime=1/60.F;io.IniFilename=nullptr;
    pushBoldFont(); popBoldFont();
    azurerender::EditorTheme::apply(2);
    const int hooks = GImGui->Hooks.Size;
    check(ImGui::GetStyle().FramePadding.y == 6 && ImGui::GetStyle().ScrollbarSize == 22 &&
          ImGui::GetStyle().FrameBorderSize == 1,
          "Theme density scales with DPI");
    azurerender::EditorTheme::apply(1);
    check(GImGui->Hooks.Size == hooks, "DPI changes keep a single density callback per context");
    const auto& style = ImGui::GetStyle();
    const auto same = [](ImVec4 a, ImVec4 b) { return ImGui::ColorConvertFloat4ToU32(a) == ImGui::ColorConvertFloat4ToU32(b); };
    const auto* palette = style.Colors;
    check(same(palette[ImGuiCol_WindowBg], theme.surface) && same(palette[ImGuiCol_DockingEmptyBg], theme.recessed) &&
          same(palette[ImGuiCol_FrameBg], theme.recessed) && same(palette[ImGuiCol_Header], theme.control) &&
          same(palette[ImGuiCol_Button], theme.control) && same(palette[ImGuiCol_ButtonHovered], theme.hover) &&
          same(palette[ImGuiCol_Border], theme.fieldBorder) &&
          same(palette[ImGuiCol_Separator], theme.border), "Surface, regions and recessed fields");
    check(same(palette[ImGuiCol_CheckMark], theme.primaryText) &&
          same(palette[ImGuiCol_CheckboxSelectedBg], theme.accent), "Selected checkbox contrast");
    check(same(palette[ImGuiCol_Tab], theme.recessed) && same(palette[ImGuiCol_TabDimmed], theme.recessed) &&
          same(palette[ImGuiCol_TabSelected], theme.surface) && same(palette[ImGuiCol_TabDimmedSelected], theme.surface) &&
          same(palette[ImGuiCol_TabSelectedOverline], theme.accent), "Integrated dock tabs");
    check(style.FrameBorderSize == 1 && style.FramePadding.x == 6 && style.FramePadding.y == 3 &&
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
    const auto* regular = ImGui::GetFont();
    pushBoldFont();
    check(ImGui::GetFont() == regular, "No title face falls back to the active font");
    popBoldFont();
    ImGui::End();ImGui::Render();
    checkFieldFrames();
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
                  !contains(theme.fieldBorder), "Selected toolbar button has a filled state and no outline");
            check(ImGui::GetStyle().FrameBorderSize == 1, "Button restores its host's border override");
        }
        ImGui::End();
        ImGui::Render();
    }
    ImGui::DestroyContext();
    ImGui::CreateContext();
    auto& other = ImGui::GetIO();
    other.IniFilename = nullptr;
    other.DisplaySize = {800, 600};
    auto* body = other.Fonts->AddFontDefault();
    ImFontConfig config;
    std::snprintf(config.Name, sizeof(config.Name), "%s", boldFontName);
    auto* title = other.Fonts->AddFontDefault(&config);
    other.Fonts->GetTexDataAsRGBA32(&pixels,&width,&height);
    other.Fonts->SetTexID(1);
    ImGui::NewFrame();
    pushBoldFont();
    check(title != body && ImGui::GetFont() == title, "A new atlas resolves its own title face");
    pushBoldFont(18);
    check(ImGui::GetFontSize() == 18, "Heading size override");
    popBoldFont();
    popBoldFont();
    check(ImGui::GetFont() == body, "Nested headings restore body type");
    ImGui::Render();
    ImGui::DestroyContext();std::cout<<"UI type, field frames, metrics, selected hover and scopes passed\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';if(ImGui::GetCurrentContext())ImGui::DestroyContext();return 1;}}
