#ifdef AZURERENDER_HAS_IMGUI
#include "editor/environment/StudioLightPicker.hpp"
#include "editor/EditorSession.hpp"
#include "runtime/RenderEnvironmentConfiguration.hpp"
#include "ui/Widgets.hpp"
#include "ui/localization/Localization.hpp"
#include <algorithm>
#include <cmath>

namespace azurerender {
namespace {
using ui::tr;
using Image = ui::PreviewImage;
using Preview = StudioLightPreview;
const std::string& title(const StudioLight& light) {
    return ui::language() == ui::Language::Chinese ? light.title : light.english;
}
std::string groupName(const std::string& group) {
    if (group.empty()) return tr("全部");
    if (group == "studio") return tr("影棚");
    if (group == "interior") return tr("室内");
    if (group == "architecture") return tr("建筑");
    if (group == "nature") return tr("自然");
    if (group == "sky") return tr("天空");
    if (group == "reference") return tr("对照");
    return group;
}
void choose(EditorSession& session, const SkySettings& sky, const StudioLight* light) {
    auto world = sky.world;
    world.studioLight = light ? light->id : "";
    const auto mode = light ? SkyMode::Environment : SkyMode::Procedural;
    if (!light) world = {};
    session.edit("render.settings", {{"values", {{"skyMode",static_cast<int>(mode)},
        {"worldEnvironment",encodeWorldEnvironment(world)}}}});
}
void credit(const StudioLight& light) {
    ImGui::BeginTooltip();
    ImGui::TextUnformatted(light.name.c_str());
    ImGui::TextDisabled("%s  /  %s", light.author.c_str(), light.license.c_str());
    ImGui::TextDisabled("%s  /  %u × %u", groupName(light.group).c_str(), light.width, light.width/2);
    ImGui::EndTooltip();
}
} // namespace

void StudioLightPicker::preview(EditorSession& session, const SkySettings& sky, const StudioLight& light,
                                float dpi, const Observe& observe) {
    const auto key = nlohmann::json::array({sky.world.studioLight, sky.intensity, sky.rotationDegrees, sky.color,
        static_cast<unsigned>(sky.mode), sky.world.backgroundBlur, sky.world.backgroundExposure,
        sky.world.backgroundOpacity, probes_}).dump();
    Image::Load load;
    if (!preview_.current(key))
        load = [generator = generator_, light, sky, probes = probes_] { return generator->lighting(light, sky, probes); };
    const auto state = preview_.request(key, std::move(load), light.id);
    const auto position = ImGui::GetCursorScreenPos();
    const float width = std::max(1.F, ImGui::GetContentRegionAvail().x);
    const ImVec2 extent{width, width * Preview::height / Preview::width};
    ImGui::InvisibleButton("##studio-preview", extent);
    observe("environment.preview");
    if (!preview_.drawAt(position,extent,5*dpi)) {
        const auto text = tr(state == Image::State::Failed ? "预览不可用" : "载入预览…");
        const auto size = ImGui::CalcTextSize(text);
        ImGui::GetWindowDrawList()->AddText({position.x+(width-size.x)*.5F,position.y+(extent.y-size.y)*.5F},
                                           ImGui::GetColorU32(ImGuiCol_TextDisabled), text);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        ImGui::SetTooltip("%s",tr("拖动旋转环境，双击切换材质球"));
        if (ImGui::IsMouseDoubleClicked(0)) probes_ = !probes_;
    }
    if (ImGui::IsItemActivated()) dragStartDegrees_ = sky.rotationDegrees;
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(0)) {
        // Include motion before Dear ImGui crossed the drag threshold. A
        // round trip to the press position must restore the exact heading.
        const float offset = ImGui::GetMouseDragDelta(0).x * Preview::spanDegrees / width;
        const float raw = dragStartDegrees_ - offset;
        const float angle = std::abs(raw) > 360.F ? std::fmod(raw,360.F) : raw;
        if (angle != sky.rotationDegrees)
            session.edit("render.settings",{{"values",{{"skyRotation",angle}}}},"studio-rotate");
    }
    if (ImGui::IsItemDeactivated()) session.edit("history.end-edit");
}

void StudioLightPicker::popup(EditorSession& session, const SkySettings& sky, float dpi, const Observe& observe) {
    const auto& library = StudioLightLibrary::installed().entries();
    const auto size = ImGui::GetMainViewport()->WorkSize;
    const float width = std::min(696*dpi, .89F*size.x);
    ImGui::SetNextWindowSizeConstraints({width,0}, {width,size.y*.88F});
    if (!ImGui::BeginPopup("##studio-library")) return;
    ImGui::TextUnformatted(tr("环境贴图库"));
    ImGui::SameLine();
    ImGui::TextDisabled("  %u",static_cast<unsigned>(library.size()));
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    std::vector<std::string> groups{""};
    for (const auto& entry : library)
        if (std::find(groups.begin(), groups.end(), entry.group) == groups.end()) groups.push_back(entry.group);
    ImGui::Spacing();
    for (const auto& group : groups) {
        const auto name = groupName(group);
        if (&group != &groups.front() && ImGui::GetContentRegionAvail().x > 0 &&
            ImGui::GetItemRectMax().x + gap + ui::buttonWidth(name.c_str()) <
                ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x)
            ImGui::SameLine();
        ui::ButtonOptions options;
        options.selected = group_ == group;
        if (ui::button(name.c_str(),options)) { group_ = group; page_ = 0; }
        observe("environment.filter." + (group.empty() ? std::string("all") : group));
    }
    std::vector<int> lights;
    for (int i = 0; i < int(library.size()); ++i)
        if (group_.empty() || group_ == library[i].group) lights.push_back(i);
    const int pages = (int(lights.size()) + Preview::capacity - 1)/Preview::capacity;
    page_ = std::clamp(page_,0,std::max(0,pages-1));
    const int first = page_ * Preview::capacity;
    const int count = std::min(Preview::capacity,int(lights.size()) - first);
    const bool singlePage = library.size() <= Preview::capacity;
    const auto key = singlePage ? "library" : group_ + "/" + std::to_string(page_);
    Image::Load load;
    if (!sheet_.current(key)) {
        std::vector<StudioLight> slice;
        for (int i = 0; i < count; ++i) slice.push_back(library[lights[first+i]]);
        load = [slice=std::move(slice)] { return Preview::contactSheet(slice); };
    }
    const auto state = sheet_.request(key,std::move(load));
    ImGui::Spacing();
    const auto tokens = ui::ThemeTokens::dark();
    const float usable = ImGui::GetContentRegionAvail().x;
    const int columns = std::clamp(int((usable+gap)/(76*dpi+gap)), 1, Preview::columns);
    const float cell = std::floor((usable-(columns-1)*gap)/columns);
    // Reserve space for the actual filter rows, footer and optional pager.
    // On very small displays keep legible thumbnails and let the popup scroll.
    const int rows = std::max(1, (count + columns - 1) / columns);
    const auto& style = ImGui::GetStyle();
    const float footer = style.WindowPadding.y + (pages > 1 ? 2.F : 1.F) *
                         ImGui::GetFrameHeightWithSpacing() + 3.F * style.ItemSpacing.y + 2.F;
    const float fit = (size.y * .88F - ImGui::GetCursorPosY() - footer) / rows -
                      ImGui::GetTextLineHeightWithSpacing() - 21*dpi;
    const float side = std::max(1.F, std::min({76*dpi, cell-12*dpi, std::max(40*dpi, std::floor(fit))}));
    for (int i=0; i<count; ++i) {
        const auto& light = library[lights[first+i]];
        if (i%columns) ImGui::SameLine(0,gap);
        ImGui::PushID(light.id.c_str());
        const auto pos = ImGui::GetCursorScreenPos();
        const auto label = title(light).c_str();
        const ImVec2 extent{cell,side+ImGui::GetTextLineHeight()+21*dpi};
        const bool picked = ImGui::InvisibleButton("##select",extent,ImGuiButtonFlags_EnableNav);
        observe("environment.asset." + light.id);
        const bool active = sky.world.studioLight == light.id;
        const bool hover = ImGui::IsItemHovered() || ImGui::IsItemFocused();
        const ImVec2 end{pos.x+extent.x,pos.y+extent.y};
        auto* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(pos,end,ImGui::GetColorU32(active ? tokens.selected : hover ? tokens.hover : tokens.recessed),5*dpi);
        const ImVec2 origin{pos.x+(cell-side)*.5F,pos.y+6*dpi};
        const int tile = singlePage ? lights[first+i] : i;
        const int col = tile%Preview::columns, row = tile/Preview::columns;
        const ImVec2 startUV{float(col)/Preview::columns,float(row)/Preview::rows};
        const ImVec2 endUV{float(col+1)/Preview::columns,float(row+1)/Preview::rows};
        if (state == Image::State::Ready) sheet_.drawAt(origin,{side,side},0,startUV,endUV);
        else draw->AddCircleFilled({origin.x+side*.5F,origin.y+side*.5F},side*.48F,ImGui::GetColorU32(tokens.control));
        if (active) draw->AddRect(pos,end,ImGui::GetColorU32(tokens.accent),5*dpi,0,1.5F*dpi);
        const float len = ImGui::CalcTextSize(label).x;
        const float scale = std::min(1.F, (cell-4*dpi)/std::max(1.F,len));
        draw->AddText(ImGui::GetFont(),ImGui::GetFontSize()*scale,
                      {pos.x+(cell-len*scale)*.5F,origin.y+side+6*dpi},
                      ImGui::GetColorU32(active?tokens.accent:tokens.text),label);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) credit(light);
        ImGui::PopID();
        if (picked) {
            choose(session,sky,&light);
            ImGui::CloseCurrentPopup();
        }
    }
    if (state == Image::State::Failed) ImGui::TextDisabled("%s",tr("预览不可用"));
    if (pages > 1) {
        if (ImGui::ArrowButton("##previous", ImGuiDir_Left)) page_ = (page_+pages-1)%pages;
        ImGui::SameLine(); ImGui::Text("%d / %d",page_+1,pages); ImGui::SameLine();
        if (ImGui::ArrowButton("##next", ImGuiDir_Right)) page_ = (page_+1)%pages;
    }
    ImGui::Separator();
    if (ui::button(tr("使用场景默认环境"))) {
        choose(session,sky,nullptr);
        ImGui::CloseCurrentPopup();
    }
    observe("environment.default");
    ImGui::EndPopup();
}

void StudioLightPicker::draw(EditorSession& session, const SkySettings& sky, float dpi, const Observe& observe) {
    const auto& library = StudioLightLibrary::installed();
    // Prepare the common single-page atlas when the inspector is opened.
    // Changing categories then only remaps UVs, including on the first click.
    if (library.entries().size() <= Preview::capacity) {
        Image::Load load;
        if (!sheet_.current("library"))
            load = [lights = library.entries()] { return Preview::contactSheet(lights); };
        sheet_.request("library", std::move(load));
    }
    const auto* active = sky.world.selected() ? &library.require(sky.world.studioLight) : nullptr;
    const auto name = active ? title(*active) + "    " + std::to_string(active->width/1024) +
        (active->hdr ? "K  HDR" : "K  JPG") : std::string(tr("选择 HDRI…"));
    ui::ButtonOptions options;
    options.size = {-1.F,ImGui::GetFrameHeight()+4*dpi};
    options.variant = active ? ui::ButtonVariant::Default : ui::ButtonVariant::Primary;
    if (ui::button((name+"###choose-world").c_str(), options)) ImGui::OpenPopup("##studio-library");
    observe("environment.library");
    if (active && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) credit(*active);
    popup(session,sky,dpi,observe);
    if (active) {
        preview(session,sky,*active,dpi,observe);
        ImGui::Checkbox(tr("材质球###probes"),&probes_);
        observe("environment.probes");
        if (probes_ && ImGui::GetContentRegionAvail().x > 228*dpi) {
            ImGui::SameLine();
            ImGui::TextDisabled("%s",tr("哑光  /  金属"));
        }
    }
}
} // namespace azurerender
#endif
