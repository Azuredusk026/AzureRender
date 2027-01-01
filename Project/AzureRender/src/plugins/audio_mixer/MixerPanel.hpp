#pragma once
#include "MixerSession.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include "ui/Widgets.hpp"
#include "ui/localization/Localization.hpp"

namespace azurerender::audio_mixer {
// Plugin-specific phrases stay with the panel. The mix file and edit commands
// always use the stable bus keys from MixSettings, regardless of UI language.
inline const char* caption(const char* english,const char* traditional) {
    return ui::tr(ui::language()==ui::Language::TraditionalChinese ? traditional : english);
}

inline const char* busName(std::size_t bus) {
    static constexpr std::array<const char*,buses.size()> names{
        "Master","Music","Ambience","Voice","Sound Effects","Interface","Foley"};
    static constexpr std::array<const char*,buses.size()> traditional{
        "主輸出","背景音樂","環境音","語音","音效","介面音效","擬音"};
    return caption(names[bus],traditional[bus]);
}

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
    bool button(const char* label,const std::string& id,const char* help,
                ui::ButtonVariant style = ui::ButtonVariant::Default,bool disabled = false,
                bool selected = false,float width = 0);
    bool menuItem(const char* label,const std::string& id,const char* help,
                  bool enabled = true,bool selected = false) const;
    bool run(const std::string& action,Json args = Json::object(),const std::string& merge = {});
    void control(std::size_t bus,const std::string& field,Json value,bool drag = false);
    void draw();
    void toolbar();
    void refreshAssets();
    void binding();
    bool presetMenu();
    void presetPicker();
    void monitorConfirmation();
    void expandItem();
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
