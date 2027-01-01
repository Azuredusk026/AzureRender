#include "EditorWorkspace.hpp"
#include "ui/UiMetrics.hpp"
#include "foundation/Environment.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
namespace azurerender {
namespace {
std::uint64_t layoutHash(const std::filesystem::path& path) {
    std::ifstream file(path,std::ios::binary);
    if(!file)throw std::runtime_error("Cannot read docking data");
    std::uint64_t hash=14695981039346656037ULL;
    char value;
    while(file.get(value)){hash^=static_cast<unsigned char>(value);hash*=1099511628211ULL;}
    return hash;
}
}
void EditorWorkspace::reset() {
    pendingFocus_.clear();
    preset_="custom";
    panels_={{"viewport","Scene###viewport"},{"outliner","Hierarchy###outliner"},
        {"inspector","Inspector###inspector"},{"assets","Project###assets"},
        {"capture","Capture###capture",false},{"console","Console###console"},
        {"build","Build Settings###build",false},{"animation","Animation###animation",false},
        {"render-graph","Render Graph###render-graph",false},
        {"workbench-presets","Draft Presets###workbench-presets",false},
        {"gameplay-debug","Runtime Diagnostics###gameplay-debug",false},
        {"settings","Project Settings###settings",false},{"projects","Project Center###projects",false},
        {"environment","Lighting###environment",false}};
    panels_.insert(panels_.end(),extraPanels_.begin(),extraPanels_.end());
    for (const auto& extra : extraPanels_) setVisible(extra.id, false);
}
void EditorWorkspace::setProjectDetail(const std::string& id, bool enabled) {
    if (std::none_of(extraPanels_.begin(), extraPanels_.end(), [&](const auto& p) { return p.id == id; }))
        throw std::invalid_argument("Unknown project panel: " + id);
    if (enabled) projectDetails_.insert(id);
    else projectDetails_.erase(id);
}
void EditorWorkspace::resetForProject() {
    reset();
    if (hasProjectDetails())
        for (auto& panel : panels_) panel.visible = panel.id == "viewport" || projectDetail(panel.id);
}
void EditorWorkspace::preset(const std::string& id) {
    if(id!="authoring"&&id!="debugging"&&id!="workbench")throw std::invalid_argument("Unknown workspace preset");
    reset();preset_=id;
    for(auto& panel:panels_) {
        if (id == "workbench") {
            panel.visible = panel.id == "viewport" || panel.id == "outliner" || panel.id == "inspector" ||
                panel.id == "animation" || panel.id == "environment" || panel.id == "render-graph" ||
                panel.id == "workbench-presets" || projectDetail(panel.id);
            continue;
        }
        if (id == "debugging" && (panel.id == "gameplay-debug" || panel.id == "capture"))
            panel.visible = true;
    }
}
void EditorWorkspace::registerPanel(std::string id,std::string title,bool visible) {
    if(id.empty()||title.empty()||id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.")!=std::string::npos
        ||title.find("###")!=std::string::npos||panels_.size()>=64)throw std::invalid_argument("Invalid panel declaration");
    for(const auto& panel:panels_)if(panel.id==id)throw std::invalid_argument("Duplicate panel identity");
    EditorPanelState panel{std::move(id),{},visible};panel.title=std::move(title)+"###"+panel.id;
    extraPanels_.push_back(panel);panels_.push_back(std::move(panel));
}
void EditorWorkspace::requestPanelFocus(const std::string& id) {
    if (visible(id)) pendingFocus_ = id;
}
bool EditorWorkspace::consumePanelFocus(std::string_view id) {
    if (id.empty() || id != pendingFocus_) return false;
    pendingFocus_.clear();
    return true;
}
void EditorWorkspace::unregisterPanel(const std::string& id) {
    const auto match = [&](const auto& p) { return p.id == id; };
    auto it = std::find_if(extraPanels_.begin(), extraPanels_.end(), match);
    if (it == extraPanels_.end()) throw std::invalid_argument("Not an extension panel: " + id);
    if (pendingFocus_ == id) pendingFocus_.clear();
    extraPanels_.erase(it);
    panels_.erase(std::remove_if(panels_.begin(), panels_.end(), match), panels_.end());
    projectDetails_.erase(id);
}
bool* EditorWorkspace::open(const std::string& id) {
    for(auto& panel:panels_)if(panel.id==id)return &panel.visible;
    throw std::invalid_argument("Unknown editor panel: "+id);
}
bool EditorWorkspace::visible(const std::string& id) const {
    for(const auto& panel:panels_)if(panel.id==id)return panel.visible;
    throw std::invalid_argument("Unknown editor panel: "+id);
}
void EditorWorkspace::setVisible(const std::string& id,bool value) {
    *open(id) = value;
    if (!value && pendingFocus_ == id) pendingFocus_.clear();
}
nlohmann::json EditorWorkspace::snapshot() const {
    nlohmann::json result={{"version",version},{"preset",preset_},{"panels",nlohmann::json::object()}};
    for(const auto& panel:panels_)result["panels"][panel.id]=panel.visible;
    result["overlayPolicies"]=overlayPolicies;
    return result;
}
bool EditorWorkspace::load(const std::filesystem::path& directory) noexcept {
    reset();diagnostic.clear();
    if(!std::filesystem::exists(directory/"workspace.json"))return false;
    try {
        std::ifstream file(directory/"workspace.json");nlohmann::json state;file>>state;
        const auto& format = state.at("version");
        if (!format.is_number_integer()) throw std::runtime_error("layout version");
        if(format==2)return false;
        if(format!=3 && format!=version)throw std::runtime_error("layout version");
        if(std::filesystem::exists(directory/"layout.ini") &&
            state.at("layoutHash").get<std::uint64_t>()!=layoutHash(directory/"layout.ini"))
            throw std::runtime_error("docking data integrity");
        auto candidate=panels_;
        for(auto& panel:candidate) {
            if (format == 3 && (panel.id == "render-graph" || panel.id == "workbench-presets")) continue;
            const bool extension=(panel.id=="settings"||panel.id=="projects"||panel.id=="environment")||std::any_of(extraPanels_.begin(),extraPanels_.end(),[&](const auto& extra){return extra.id==panel.id;});
            if(extension&&!state.at("panels").contains(panel.id))continue;
            panel.visible=state.at("panels").at(panel.id).get<bool>();
        }
        const auto preset=state.value("preset",std::string("custom"));
        if(preset!="custom"&&preset!="authoring"&&preset!="debugging"&&!(format==version&&preset=="workbench"))
            throw std::runtime_error("Invalid workspace preset");
        auto policies=overlayPolicies;
        if(state.contains("overlayPolicies"))for(const auto& field:state.at("overlayPolicies").items()){const auto policy=field.value().get<std::string>();if(policy!="hidden"&&policy!="selected"&&policy!="all")throw std::invalid_argument("Invalid helper policy");policies[field.key()]=policy;}
        panels_=std::move(candidate);preset_=preset;overlayPolicies=std::move(policies);return true;
    }catch(...) { diagnostic="Invalid workspace configuration. Default layout loaded.";return false; }
}
void EditorWorkspace::save(const std::filesystem::path& directory) const {
    std::filesystem::create_directories(directory);
    const auto pending=directory/"workspace.pending";
    auto state=snapshot();
    if(std::filesystem::exists(directory/"layout.ini"))state["layoutHash"]=layoutHash(directory/"layout.ini");
    {std::ofstream file(pending);file<<state.dump(2);if(!file)throw std::runtime_error("Cannot save workspace");}
    // Replace only the editor-owned state file.
    std::filesystem::copy_file(pending,directory/"workspace.json",std::filesystem::copy_options::overwrite_existing);
    std::filesystem::remove(pending);
}
std::filesystem::path EditorWorkspace::configDirectory() {
    if(const auto path=environmentPath("AZURERENDER_EDITOR_CONFIG"))return *path;
    if(const auto path=environmentPath("LOCALAPPDATA"))return *path/"AzureRender/editor";
    if(const auto path=environmentPath("XDG_CONFIG_HOME"))return *path/"AzureRender/editor";
    if(const auto path=environmentPath("HOME"))return *path/".config/AzureRender/editor";
    return std::filesystem::temp_directory_path()/"AzureRender/editor";
}
std::string_view EditorWorkspace::defaultDockAnchor(std::string_view panel) {
    // UI Builder is registered under the original hierarchy panel ID.
    if (panel == "story-writing" || panel == "animator-graph" || panel == "material-graph" ||
        panel == "ui-builder" || panel == "ui-hierarchy") return "viewport";
    if (panel == "audio-mixer" || panel == "animation") return "assets";
    return {};
}
EditorWorkspaceLayout EditorWorkspace::layout(float width,float height,float dpi,bool compact) {
    if(!std::isfinite(dpi)||dpi<=0)throw std::invalid_argument("Invalid DPI");
    dpi=std::clamp(dpi,.75F,3.F);
    const auto metrics=ui::UiMetrics::fromScale(dpi);
    EditorWorkspaceLayout r;r.menu=metrics.menuHeight;r.toolbar=metrics.toolbarHeight;r.status=metrics.statusHeight;
    r.compact = compact || width/dpi < 1280 || height/dpi < 720;
    const bool shortWindow = compact || height/dpi <= 800;
    // Budget the central dock against the whole client, including both bars.
    // At extreme scale, keep one readable row in each dock and a usable image.
    const auto host = std::max(1.F, height - r.menu - r.toolbar - r.status);
    r.bottom = std::min(host * .38F, std::clamp(height * (shortWindow ? .12F : .126F), 88.F * dpi, 172.F * dpi));
    const auto viewHeight = std::max(1.F, host - r.bottom - 2.F);
    // The viewport tab also has a height. Count only the image when the sidebars fit.
    const float imageHeight = std::max(1.F, viewHeight - metrics.controlHeight);
    const float sideBudget = width - .603F * width * height / imageHeight - 4.F;
    const float minimum = height/dpi < 720 || width/dpi < 1120 ? std::min(width*.40F, 310.F*dpi) : width*.18F;
    const float sides = std::min(560.F*dpi, std::clamp(sideBudget, minimum, width*.40F));
    r.left = std::round(sides * (sides < 260.F*dpi ? .43F : .40F));
    r.right = std::round(sides-r.left);
    r.viewportWidth = std::max(1.F, width - r.left - r.right - 4.F);
    r.viewportHeight = viewHeight;
    return r;
}
}
