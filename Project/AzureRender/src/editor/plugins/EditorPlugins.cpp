#include "EditorPlugins.hpp"
#include "editor/EditorSession.hpp"

#include <fstream>
#include <set>

namespace azurerender {
namespace {
using Json = nlohmann::json;
using Selection = std::map<std::string, Json>;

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

EditorPlugins::EditorPlugins(EditorSession& session) : commands_(editorOperations(session)) {
    commands_.add({"plugin.describe", 1, {{"type","object"},{"properties",Json::object()}}},
        [this](EditorContext&, const Json&) { return Json{{"active",active_}}; });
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
    for (const auto& descriptor : catalog.descriptors()) {
        auto it = enabled.find(descriptor.id);
        if (it == enabled.end()) continue;
        instances_.push_back(catalog.create(descriptor.id));
        EditorPluginContext bindings{session, target, it->second, panels, commands_, overlays_,
                                     assets_, documents_, diagnostics_, views_, services_};
        services_.package_ = documents_.package_ = descriptor.id;
        instances_.back()->install(bindings);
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
    for (std::size_t i=0; i<panels_.size(); ++i)
        toolGroups_[panelOwners[i]].emplace_back(panels_[i]->id());
    registerPackages(catalog,session,target);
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
    for (const auto& panel : panels_)
        result.registerPanel(std::string(panel->id()), std::string(panel->title()), false);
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
