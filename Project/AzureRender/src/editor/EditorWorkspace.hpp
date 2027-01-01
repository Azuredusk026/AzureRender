#pragma once
#include <array>
#include <algorithm>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>
#include <nlohmann/json.hpp>

namespace azurerender {
enum class EditorSettingsPage { Preferences, Project, Diagnostics, Content, SceneRendering, Count };
struct EditorPanelState { std::string id, title; bool visible = true; };
struct EditorWorkspaceLayout {
    float menu = 24, toolbar = 32, status = 22, left = 220, right = 320, bottom = 220;
    float viewportWidth = 0, viewportHeight = 0;
    bool compact = false;
};
class EditorWorkspace {
public:
    static constexpr int version = 4;
    EditorWorkspace() { reset(); }
    void reset();
    void preset(const std::string& id);
    const std::string& presetId() const noexcept { return preset_; }
    void setProjectDetail(const std::string& id, bool enabled);
    bool projectDetail(const std::string& id) const { return projectDetails_.count(id) != 0; }
    bool offered(const std::string& id) const { return std::any_of(panels_.begin(),panels_.end(),[&](const auto& p){ return p.id == id; }); }
    bool hasProjectDetails() const noexcept { return !projectDetails_.empty(); }
    void resetForProject();
    std::vector<EditorPanelState>& panels() { return panels_; }
    const std::vector<EditorPanelState>& panels() const { return panels_; }
    bool visible(const std::string& id) const;
    bool* open(const std::string& id);
    void setVisible(const std::string& id, bool value);
    // One deferred focus request per workspace. Only the matching visible tab consumes it.
    void requestPanelFocus(const std::string& id);
    bool consumePanelFocus(std::string_view id);
    void unregisterPanel(const std::string& id);
    void registerPanel(std::string id,std::string title,bool visible=false);
    bool load(const std::filesystem::path& directory) noexcept;
    void save(const std::filesystem::path& directory) const;
    static std::filesystem::path configDirectory();
    static EditorWorkspaceLayout layout(float width, float height, float dpi, bool compact=false);
    // Stable panel ID of the preferred tab group. Empty leaves the layout's own placement intact.
    static std::string_view defaultDockAnchor(std::string_view panel);
    static std::array<float,2> ndcToScreen(float x, float y) { return {(x+1)*.5F,(y+1)*.5F}; }
    nlohmann::json snapshot() const;
    std::string diagnostic;
    EditorSettingsPage settingsCategory = EditorSettingsPage::Preferences;
    void showSettings(EditorSettingsPage page) {
        settingsCategory = page;
        setVisible("settings", true);
    }
    std::map<std::string,std::string> overlayPolicies{{"grid","all"},{"light","selected"},{"camera","selected"}};
private:
    std::string pendingFocus_;
    std::string preset_="custom";
    std::vector<EditorPanelState> panels_;
    std::vector<EditorPanelState> extraPanels_;
    std::set<std::string> projectDetails_;
};
}
