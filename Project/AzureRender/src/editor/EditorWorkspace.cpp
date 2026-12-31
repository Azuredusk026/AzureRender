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
    preset_="custom";
    panels_={{"viewport","场景###viewport"},{"outliner","场景层级###outliner"},
        {"inspector","属性###inspector"},{"assets","资源###assets"},
        {"capture","捕获###capture",false},{"console","日志###console"},
        {"build","发布项目###build",false},{"animation","动画预览###animation",false},
        {"render-graph","渲染图###render-graph",false},
        {"workbench-presets","草稿预设###workbench-presets",false},
        {"gameplay-debug","运行诊断###gameplay-debug",false},{"settings","设置###settings",false},{"projects","项目中心###projects",false},{"environment","环境###environment",false}};
    panels_.insert(panels_.end(),extraPanels_.begin(),extraPanels_.end());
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
        if(std::any_of(extraPanels_.begin(),extraPanels_.end(),[&](const auto& p){return p.id==panel.id;}))continue;
        panel.visible=panel.id=="viewport"||panel.id=="outliner"||panel.id=="inspector"||panel.id=="assets"||
            (id=="debugging"&&(panel.id=="console"||panel.id=="gameplay-debug"||panel.id=="capture"));
    }
}
void EditorWorkspace::registerPanel(std::string id,std::string title,bool visible) {
    if(id.empty()||title.empty()||id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.")!=std::string::npos
        ||title.find("###")!=std::string::npos||panels_.size()>=64)throw std::invalid_argument("Invalid panel declaration");
    for(const auto& panel:panels_)if(panel.id==id)throw std::invalid_argument("Duplicate panel identity");
    EditorPanelState panel{std::move(id),{},visible};panel.title=std::move(title)+"###"+panel.id;
    extraPanels_.push_back(panel);panels_.push_back(std::move(panel));
}
void EditorWorkspace::unregisterPanel(const std::string& id) {
    const auto match = [&](const auto& p) { return p.id == id; };
    auto it = std::find_if(extraPanels_.begin(), extraPanels_.end(), match);
    if (it == extraPanels_.end()) throw std::invalid_argument("Not an extension panel: " + id);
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
void EditorWorkspace::setVisible(const std::string& id,bool value){*open(id)=value;}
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
            if (panel.id == "npr-study" && !projectDetail(panel.id)) panel.visible = false;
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
EditorWorkspaceLayout EditorWorkspace::layout(float width,float height,float dpi,bool compact) {
    if(!std::isfinite(dpi)||dpi<=0)throw std::invalid_argument("Invalid DPI");
    dpi=std::clamp(dpi,.75F,3.F);
    const auto metrics=ui::UiMetrics::fromScale(dpi);
    EditorWorkspaceLayout r;r.menu=metrics.menuHeight;r.toolbar=metrics.toolbarHeight;r.status=metrics.statusHeight;
    r.compact=compact || width/dpi<1280 || height/dpi<720;
    r.left=std::min(240*dpi,width*.20F);r.right=std::min(320*dpi,width*.26F);
    r.bottom=r.compact?88*dpi:220*dpi;
    r.viewportWidth=width-r.left-r.right;
    r.viewportHeight=height-r.menu-r.toolbar-r.status-r.bottom-36*dpi;
    return r;
}
}
