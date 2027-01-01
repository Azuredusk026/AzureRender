#pragma once
#include "MixerSession.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include "ui/Widgets.hpp"
#include "ui/localization/Localization.hpp"

namespace azurerender::audio_mixer {
struct PanelState {
    std::string document, asset, error, receipt;
    std::size_t route = 1;
    bool expanded = false, loop = true;
    std::uint64_t assetVersion = 0;
    std::vector<std::string> clips;
    std::vector<std::pair<std::string,std::string>> presets;
    ImGuiTextFilter filter;
};

struct PanelFrame {
    EditorSession& session;
    MixerSession& mixer;
    PanelState& state;
    const EditorPanelUi& ui;
    float dpi;
    const ui::ThemeTokens theme = ui::ThemeTokens::dark();

    void observe(const std::string& id) const { ui.observe("audio."+id); }
    bool button(const char* label,const std::string& id,ui::ButtonVariant style = ui::ButtonVariant::Default,
                bool disabled = false,bool selected = false,float width = 0);
    bool run(const std::string& action,Json args = Json::object(),const std::string& merge = {});
    void control(std::size_t bus,const std::string& field,Json value,bool drag = false);
    void draw();
    void toolbar();
    void refreshAssets();
    void presets();
    void audition();
    void strip(std::size_t bus);
    void busMenu(std::size_t bus);
    void meters(const Level& level,float height,float width);
    void routing();
    void sourceGuide();
    void voices(bool live);
    void scene();
    void compact();
};
}
