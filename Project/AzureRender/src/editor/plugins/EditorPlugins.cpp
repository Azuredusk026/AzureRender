#include "EditorPlugins.hpp"
#include "editor/EditorSession.hpp"
#include "editor/shell/SceneViewHome.hpp"
#ifdef AZURERENDER_HAS_IMGUI
#include "editor/PanelContext.hpp"
#include "ui/Containers.hpp"
#include "ui/localization/Localization.hpp"
#endif

#include <algorithm>
#include <fstream>
#include <set>

namespace azurerender {
namespace {
using Json = nlohmann::json;
using Selection = std::map<std::string, Json>;

// 兼容仅注册过面板的旧扩展。新扩展直接声明分类，标题取自面板本身。
struct WindowDefaults { const char* category; const char* title = nullptr; };
WindowDefaults windowDefaults(const std::string& panel) {
    static const std::map<std::string, WindowDefaults> defaults{
        {"material-graph", {"Rendering", "Shader Graph"}}, {"npr-study", {"Rendering"}},
        {"animator-graph", {"Animation", "Animator"}}, {"audio-mixer", {"Audio"}},
        {"ui-hierarchy", {"UI Toolkit", "UI Builder"}}, {"ui-palette", {"UI Toolkit"}},
        {"ui-inspector", {"UI Toolkit"}}, {"story-writing", {"Narrative", "Story Graph"}},
        {"vfx-editor", {"Effects"}}, {"unity-import", {"General", "Unity Importer"}},
        {"package-manager", {"General", "Package Manager"}}
    };
    const auto it = defaults.find(panel);
    return it == defaults.end() ? WindowDefaults{"General"} : it->second;
}

#ifdef AZURERENDER_HAS_IMGUI
// ImGui 允许同帧按同一 ID 追加窗口内容。宿主提供本地化标题，
// 原面板继续持有筛选、启停和项目切换状态。
class PackageWindow final : public IEditorPanel {
public:
    PackageWindow(EditorWorkspace& workspace, std::unique_ptr<IEditorPanel> content)
        : workspace_(workspace), content_(std::move(content)) {}
    std::string_view id() const noexcept override { return content_->id(); }
    std::string_view title() const noexcept override { return "Package Manager"; }
    void draw(PanelContext& context) override {
        const auto* viewport = ImGui::GetMainViewport();
        const auto dpi = context.ui().dpi;
        ImGui::SetNextWindowSize({std::min(800.F*dpi, viewport->WorkSize.x*.92F),
                                  std::min(756.F*dpi, viewport->WorkSize.y*.88F)}, ImGuiCond_Appearing);
        ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing, {.5F, .5F});
        ImGui::SetNextWindowDockID(0, ImGuiCond_Always);
        {
            ui::WindowScope window(ui::tr("Package Manager###package-manager"),
                                   workspace_.open("package-manager"), ImGuiWindowFlags_NoDocking);
            if (!window) return;
        }
        content_->draw(context);
    }
private:
    EditorWorkspace& workspace_;
    std::unique_ptr<IEditorPanel> content_;
};
#endif

Selection selection(const Json& manifest, const EditorPluginRegistry& catalog, Json& warnings) {
    Selection enabled;
    if (!manifest.contains("plugins")) return enabled;
    const auto& plugins = manifest.at("plugins");
    if (!plugins.is_array() || plugins.size() > 64)
        throw std::invalid_argument("plugins must contain at most 64 entries");
    std::set<std::string> declared;
    for (const auto& row : plugins) {
        const auto item = row.is_string() ? Json{{"id",row}} : row;
        if (!item.is_object() || !item.contains("id") || !item.at("id").is_string())
            throw std::invalid_argument("Expected a plugin ID or an object with id");
        for (const auto& field : item.items())
            if (field.key()!="id" && field.key()!="enabled" && field.key()!="config")
                throw std::invalid_argument("Unknown editor plugin field: " + field.key());
        const auto original = item.at("id").get<std::string>();
        const auto id = editorPackageId(original);
        if (id != original) warnings.push_back(original+" → "+id+"（下次更改包时更新）");
        if (id.empty() || id.size()>128 || id.find_first_not_of(
                "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.")!=std::string::npos ||
            !declared.insert(id).second)
            throw std::invalid_argument("Invalid or duplicate plugin ID: " + id);
        const auto config = item.value("config", Json::object());
        if (!config.is_object()) throw std::invalid_argument("Expected plugin config object: " + id);
        if (!item.value("enabled", true)) continue;
        if (!catalog.contains(id)) throw std::invalid_argument("Unavailable editor plugin: " + id);
        enabled.emplace(id, config);
    }
    for (const auto& desc : catalog.descriptors()) {
        if (!enabled.count(desc.id)) continue;
        for (const auto& dep : desc.dependencies)
            if (!enabled.count(dep)) throw std::invalid_argument(desc.id + " 依赖 " + dep + "，请先启用依赖或停用依赖它的包。");
    }
    return enabled;
}
}

void EditorPluginContext::setWindowCategory(std::string panelId, std::string category) {
    static const std::set<std::string> categories{"General", "Rendering", "Animation", "Audio",
                                                  "UI Toolkit", "Narrative", "Effects", "Analysis"};
    if (panelId.empty() || !categories.count(category))
        throw std::invalid_argument("Invalid Window category for panel " + panelId + ": " + category);
    if (!windowCategories.emplace(panelId, std::move(category)).second)
        throw std::invalid_argument("Duplicate Window category for panel: " + panelId);
}

EditorPlugins::EditorPlugins(EditorSession& session) : commands_(editorOperations(session)) {
    // 复用投影操作向宿主发布相机变化。重设仅作用于编辑视图。
    documents_.add<SceneViewHome>([](EditorContext&, EditService&) { return std::make_shared<SceneViewHome>(); });
    const auto projection = commands_.find("viewport.projection")->handler;
    commands_.add({"viewport.reset-view", 1, {{"type","object"},{"properties",Json::object()}}, false, false, true},
        [&session, projection](EditorContext& context, const Json&) -> Json {
            const auto home = session.documentService<SceneViewHome>().initial.value_or(EditorViewDescriptor{});
            const bool ortho = home.projection == CameraProjectionKind::Orthographic;
            projection(context, {{"value", ortho ? "orthographic" : "perspective"}});
            session.viewportView() = home;
            return nullptr;
        });
    commands_.add({"plugin.describe", 1, {{"type","object"},{"properties",Json::object()}}},
        [this](EditorContext&, const Json&) { return Json{{"active",active_},{"windowGroups",windowGroups_}}; });
    commands_.add({"diagnostic.provider", 1,
                   {{"type","object"},{"properties",{{"id",{{"type","string"},{"maxLength",128}}}}},
                    {"required",{"id"}}}},
        [this](EditorContext& context, const Json& args) {
            return diagnostics_.at(args.at("id").get<std::string>())(context);
        });
}

std::unique_ptr<EditorPlugins> EditorPlugins::prepare(
        const EditorPluginRegistry& catalog, EditorSession& session, const EditorContext& target) {
    auto result = std::unique_ptr<EditorPlugins>(new EditorPlugins(session));
    result->manifest_ = readManifest(target);
    result->install(catalog, session, target);
    return result;
}

void EditorPlugins::install(const EditorPluginRegistry& catalog, EditorSession& session, const EditorContext& target) {
    report_ = {{"warnings",Json::array()}};
    const auto enabled = selection(manifest_, catalog, report_["warnings"]);
    EditorPanelRegistry panels;
    std::vector<std::string> panelOwners;
    std::map<std::string, std::map<std::string, std::string>> categories;
    std::map<std::string, std::string> assetOwners;
    for (const auto& entry : assets_.entries()) assetOwners.emplace(entry.first, "");
    for (const auto& descriptor : catalog.descriptors()) {
        auto it = enabled.find(descriptor.id);
        if (it == enabled.end()) continue;
        instances_.push_back(catalog.create(descriptor.id));
        EditorPluginContext bindings{session, target, it->second, panels, commands_, overlays_,
                                     assets_, documents_, diagnostics_, views_, services_};
        services_.package_ = documents_.package_ = descriptor.id;
        instances_.back()->install(bindings);
        categories.emplace(descriptor.id, std::move(bindings.windowCategories));
        for (const auto& entry : assets_.entries()) assetOwners.emplace(entry.first, descriptor.id);
        panelOwners.resize(panels.descriptors().size(), descriptor.id);
        active_.push_back(descriptor.id);
    }
    if (!previewModes().sources().empty()) {
        commands_.add({"preview.modes",1,{{"type","object"},{"properties",Json::object()}}},
            [this](EditorContext&,const Json&) {
                Json available=Json::array();
                for (const auto& [id,source] : previewModes().sources()) available.push_back(id);
                return Json{{"active",previewModes().active()},{"available",available}};
            });
        commands_.add({"preview.mode",1,{{"type","object"},
                       {"properties",{{"id",{{"type","string"},{"maxLength",128}}}}},
                       {"required",Json::array({"id"})}},false,false,true},
            [this](EditorContext&,const Json& args) {
                previewModes().select(args.at("id"));
                return Json{{"active",previewModes().active()}};
            });
    }
    panels_ = panels.createAll();
    for (std::size_t i = 0; i < panels_.size(); ++i) {
        const std::string id(panels_[i]->id());
        const auto& owner = panelOwners[i];
        toolGroups_[owner].push_back(id);
        auto& declarations = categories.at(owner);
        const auto category = declarations.find(id);
        windowGroups_[category == declarations.end() ? windowDefaults(id).category : category->second].push_back(id);
        declarations.erase(id);
    }
    for (const auto& [owner, declarations] : categories)
        if (!declarations.empty())
            throw std::invalid_argument("Unknown panel for " + owner + ": " + declarations.begin()->first);

    // 单面板插件自动获得打开焦点。多面板插件可用同名面板，或显式指定目标。
    for (auto& [type, editor] : assets_.entries_) {
        const auto& owner = assetOwners.at(type);
        if (owner.empty()) continue;
        const auto group = toolGroups_.find(owner);
        const auto owns = [&](const std::string& id) {
            return group != toolGroups_.end() &&
                std::find(group->second.begin(), group->second.end(), id) != group->second.end();
        };
        if (!editor.panelId.empty()) {
            if (!owns(editor.panelId)) throw std::invalid_argument("Unknown editor panel for " + owner + ": " + editor.panelId);
        } else if (owns(type)) editor.panelId = type;
        else if (group != toolGroups_.end() && group->second.size() == 1) editor.panelId = group->second.front();
    }
    registerPackages(catalog,session,target);
#ifdef AZURERENDER_HAS_IMGUI
    if (panels_.size() > panelOwners.size() && panels_.back()->id() == "package-manager")
        panels_.back() = std::make_unique<PackageWindow>(session.workspace(), std::move(panels_.back()));
#endif
}

const std::map<std::string,std::vector<std::string>>& EditorSession::toolGroups() const noexcept {
    return plugins().toolGroups();
}

std::unique_ptr<EditService> EditorPlugins::edits(
        EditorSession& session, const std::shared_ptr<EditorContext>& context, EditService::Enabled gate) const {
    // An old observer can retain a command service after a project swap.
    // Never execute a callback into an unloaded plugin or an inactive tab.
    return std::make_unique<EditService>(*context, commands_,
        [valid = std::weak_ptr<void>(lifetime_), &session, context, gate = std::move(gate)](const auto& entry) {
            return !valid.expired() && &session.context() == context.get() && gate(entry);
        });
}

EditorPlugins::~EditorPlugins() {
    lifetime_.reset();
    panels_.clear();
    while (!instances_.empty()) {
        instances_.back()->shutdown();
        instances_.pop_back();
    }
}

EditorWorkspace EditorPlugins::workspace(const EditorWorkspace& current, const EditorPlugins* previous) const {
    auto result = current;
    if (previous) for (const auto& panel : previous->panels_)
        result.unregisterPanel(std::string(panel->id()));
    for (const auto& panel : panels_) {
        const std::string id(panel->id());
        const auto title = windowDefaults(id).title;
        result.registerPanel(id, title ? std::string(title) : std::string(panel->title()), false);
    }
    if (auto* view = service<ProjectView>(); view && view->enabled()) {
        const std::string layout = view->layout();
        if (layout.empty() || layout.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-_") != std::string::npos)
            throw std::invalid_argument("Invalid project layout name");
        if (*view->detailPanel()) result.setProjectDetail(view->detailPanel(), true);
    }
    return result;
}

GameUiPreview* EditorPlugins::preview() const {
    for (const auto& entry : views_.previews.entries())
        if (auto* view = entry.second()) return view;
    return nullptr;
}

void EditorPlugins::observe(Json& report) const {
    report["plugins"] = active_;
    for (const auto& [id, query] : views_.observations.entries()) {
        auto result = query();
        if (!result.is_null() && !report.contains(id)) report[id] = std::move(result);
    }
}
} // namespace azurerender
