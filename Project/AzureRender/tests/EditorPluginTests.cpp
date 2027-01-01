#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginContext.hpp"
#include "editor/plugins/EditorPlugins.hpp"
#include "editor/shell/AssetCreation.hpp"
#include "editor/shell/AssetEditorActions.hpp"
#include "editor/shell/EditorChrome.hpp"
#include "editor/shell/HierarchyClipboard.hpp"
#include <fstream>
#include <iostream>

using namespace azurerender;
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
void check(bool ok, const char* what) { if (!ok) throw std::runtime_error(what); }
struct Counter { int count = 0; Json opened; };
struct Panel final : IEditorPanel {
    std::string_view id() const noexcept override { return "probe"; }
    std::string_view title() const noexcept override { return "Probe"; }
    void draw(PanelContext&) override {}
};
struct Probe final : IEditorPlugin {
    explicit Probe(std::vector<std::string>& log, std::string name)
        : events(log), id(std::move(name)) {}
    void install(EditorPluginContext& ctx) override {
        events.push_back("+" + id);
        if (id == "extra") return;
        ctx.panels.registerFactory({"panel.probe"}, [] { return std::make_unique<Panel>(); });
        if (ctx.config.contains("category"))
            ctx.setWindowCategory(ctx.config.value("panel", "probe"), ctx.config.at("category").get<std::string>());
        ctx.assets.add({"probe", "Probe", "probe.add"});
        ctx.assets.add({"probe-data", "Probe", "probe.open", "Probe Data", "probe.create",
                        {".probe"}, ctx.config.value("component", "azure.probe"), "Edit Probe"});
        ctx.overlays.add("probe", "Probe", [](const auto&) { return std::vector<ViewportOverlayLine>{}; });
        ctx.overlays.addCanvas("probe", [](const EditorViewportCanvas&) {});
        ctx.documents.add<Counter>([](EditorContext&, EditService&) { return std::make_shared<Counter>(); });
        ctx.diagnostics.add("probe", [](EditorContext&) { return Json{{"valid", true}}; });
        ctx.commands.add({"probe.add", 1, {{"type","object"}}},
            [&session=ctx.session, step=ctx.config.value("step", 1)](EditorContext&, const Json&) -> Json {
                return session.documentService<Counter>().count += step;
            });
        const Json text = {{"type", "string"}};
        ctx.commands.add({"probe.create", 1, editor_commands::schema({{"destination", text}}, {"destination"})},
            [](EditorContext& context, const Json& args) -> Json {
                const auto destination = args.at("destination").get<std::string>();
                const auto path = context.project().resolve(destination);
                if (fs::exists(path)) throw EditRejection("Probe already exists");
                std::ofstream(path) << "test";
                return {{"asset", asset_creation::indexSource(context, destination)}};
            });
        ctx.commands.add({"probe.open", 1, editor_commands::schema({{"asset", text}, {"node", text}})},
            [&session=ctx.session](EditorContext& context, const Json& args) -> Json {
                if (args.size() != 1 || (args.contains("asset") &&
                    !context.assets().records().count(args.at("asset").get<std::string>())))
                    throw EditRejection("Missing probe target");
                session.documentService<Counter>().opened = args;
                return nullptr;
            });
        if (ctx.config.value("fail", false)) throw std::runtime_error("probe installation failure");
    }
    void shutdown() noexcept override { events.push_back("-" + id); }
    std::vector<std::string>& events;
    std::string id;
};

std::shared_ptr<EditorContext> project(const fs::path& root, const char* name, const Json& plugins) {
    Project::create(root / name, name);
    const auto file = root / name / "project.azureproject";
    auto doc = Json::parse(std::ifstream(file));
    if (!plugins.is_null()) doc["plugins"] = plugins;
    std::ofstream(file) << doc.dump(2);
    return EditorContext::openProject(file);
}

// 模拟宿主窗口和输入。菜单、Project、Inspector 及编辑操作使用发布版本的入口。
void panelInput(const fs::path& root) {
    std::vector<std::string> events;
    EditorPluginRegistry catalog;
    catalog.registerFactory({"probe"}, [&] { return std::make_unique<Probe>(events, "probe"); });
    auto context = project(root, "input", Json::parse(R"([{"id":"probe","config":{"component":"azure.game-ui"}}])"));
    std::ofstream(context->project().resolve("assets:/Panel.rml")) << "<rml><body/></rml>";
    const auto document = asset_creation::indexSource(*context, "assets:/Panel.rml");
    EditorSession session(context, catalog);
    registerAssetCreation(session);
    check(session.edit("node.create", {{"id", "probe-node"}}) &&
          session.edit("node.select", {{"id", "probe-node"}}) &&
          session.edit("component.add", {{"type", "azure.game-ui"}}), "Select a UI Document owner");

    std::unique_ptr<ImGuiContext, decltype(&ImGui::DestroyContext)> gui(ImGui::CreateContext(), ImGui::DestroyContext);
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1440, 900};
    io.DeltaTime = 1.F / 60.F;
    unsigned char* pixels = nullptr;
    int width = 0, height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    io.Fonts->SetTexID(1);
    std::map<std::string, ImVec2> points;
    const auto observe = [&](const std::string& name) {
        const auto lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
        points[name] = {(lo.x + hi.x) * .5F, (lo.y + hi.y) * .5F};
    };
    float dpi = 1;
    Json widgets;
    HierarchyClipboard clipboard;
    EditorNotifications notifications;
    const auto ignore = [](const auto&) {};
    CorePanelServices services{session, session.workspace(), dpi, widgets, observe, ignore, ignore,
        clipboard, notifications, ignore, ignore, ignore, [] {}};
    AssetBrowserPanel browser(services);
    InspectorPanel inspector(services);
    const auto frame = [&] {
        ImGui::NewFrame();
        points.clear();
        EditorChrome::draw(session, session.workspace(), dpi, observe, &notifications, nullptr, &browser);
        auto panel = session.panelContext();
        ImGui::SetNextWindowPos({10, 100});
        ImGui::SetNextWindowSize({920, 760});
        browser.draw(panel);
        ImGui::SetNextWindowPos({940, 100});
        ImGui::SetNextWindowSize({480, 760});
        inspector.draw(panel);
        ImGui::Render();
    };
    const auto click = [&](const std::string& name, int button = ImGuiMouseButton_Left) {
        const auto found = points.find(name);
        if (found == points.end()) throw std::runtime_error("Missing editor widget: " + name);
        io.AddMousePosEvent(found->second.x, found->second.y);
        frame();
        io.AddMouseButtonEvent(button, true);
        frame();
        io.AddMouseButtonEvent(button, false);
        frame();
        frame(); // 等待弹出菜单按内容确定尺寸。
    };
    frame();
    frame();
    click("menu.Assets");
    click("menu.assets.new");
    click("asset.new.probe-data");
    const auto asset = context->assets().idForPath("assets:/NewProbeData.probe");
    check(browser.presentation.selectedAssets_.count(asset), "Assets > Create must reveal the new file");
    click("asset." + asset);
    click("asset." + asset);
    check(session.workspace().consumePanelFocus("probe") &&
          session.documentService<Counter>().opened.at("asset") == asset,
          "Double-click must dispatch the plugin command and focus its panel");
    click("component.open.azure.game-ui");
    check(session.workspace().consumePanelFocus("probe") &&
          session.documentService<Counter>().opened.at("node") == "probe-node",
          "Inspector must dispatch the selected node to the same editor");
    points["blank"] = {620, 670};
    click("blank", ImGuiMouseButton_Right);
    click("assets.context.create");
    click("asset.new.probe-data");
    const auto second = context->assets().idForPath("assets:/NewProbeData2.probe");
    check(browser.presentation.selectedAssets_.count(second), "Project > Create must reveal the second file");
    click("component.azure.game-ui");
    check(!points.count("component.open.azure.game-ui") && !points.count("reference.combo.azure.game-ui.asset"),
          "Collapsing a component hides both its editor and fields");
    click("component.azure.game-ui");
    check(points.count("component.open.azure.game-ui"), "Reopening a component restores its editor button");
    const auto source = points.at("asset." + document);
    const auto target = points.at("reference.combo.azure.game-ui.asset");
    io.AddMousePosEvent(source.x, source.y);
    frame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    frame();
    io.AddMousePosEvent(source.x + 24, source.y);
    frame();
    io.AddMousePosEvent(target.x, target.y);
    frame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    frame();
    check(context->componentData("probe-node", "azure.game-ui").at("asset") == document,
          "The editor button must leave the Project to Inspector asset drop target usable");
    check(session.edit("history.undo") && context->componentData("probe-node", "azure.game-ui").at("asset") == "",
          "The reference drop must remain undoable");
}

void exercise(const fs::path& root) {
    std::vector<std::string> log;
    EditorPluginRegistry catalog;
    for (std::string id : {"probe", "extra"}) {
        ExtensionDescriptor entry{id};
        if (id == "extra") entry.dependencies = {"probe"};
        catalog.registerFactory(entry, [&, id] { return std::make_unique<Probe>(log, id); });
    }
    const auto on = Json::parse(R"(["extra",{"id":"probe","config":{"step":3,"category":"Analysis"}}])");
    auto primary = project(root, "primary", on);
    auto disabled = project(root, "disabled", Json::parse(R"([{"id":"probe","enabled":false}])"));
    auto blank = project(root, "blank", nullptr);
    const auto active = [](EditorSession& s) {
        return s.workspace().snapshot()["panels"].contains("probe") && s.viewportOverlays().contains("probe")
            && s.edits().registry().find("probe.add") && s.plugins().panels().size() == 1;
    };
    EditorSession session(blank, catalog);
    session.setRecentProjectsPath(root / "recent.json");
    auto change = [&](auto to) {
        session.requestProject(to);
        session.pollTasks();
    };
    check(log.empty() && !active(session), "Default editor created a plugin");
    change(primary);
    check(active(session) && log == std::vector<std::string>{"+probe", "+extra"}, "Dependency order");
    check(session.edit("probe.add").value == 3 && session.edit("probe.add").value == 6, "Document service");
    check(session.assetEditors().open("probe","ref").at("operation") == "probe.add", "Asset extension");
    check(session.plugins().windowGroups().at("Analysis") == std::vector<std::string>{"probe"} &&
          session.edit("plugin.describe").value.at("windowGroups").at("Analysis") == Json::array({"probe"}),
          "Window category registration");
    const auto* editor = session.assetEditors().forComponent("azure.probe");
    check(editor && editor->panelId == "probe" && editor->openButtonLabel == "Edit Probe",
          "Component editor should target the only panel supplied by its owner");
    const auto [asset, destination] = asset_creation::createRegistered(session, *editor, "assets:/");
    const auto [next, second] = asset_creation::createRegistered(session, *editor, "assets:/");
    check(asset != next && destination == "assets:/NewProbeData.probe" && second == "assets:/NewProbeData2.probe",
          "Create must index an asset in the selected folder without overwriting a previous source");
    const auto opened = session.assetEditors().open("unknown", asset, destination);
    check(opened.at("operation") == "probe.open" && opened.at("panelId") == "probe" &&
          opened.at("asset") == asset, "Extension lookup for unknown runtime asset type");
    asset_editor::activate(session, *editor, {{"asset", asset}});
    check(session.workspace().visible("probe") && session.workspace().consumePanelFocus("probe") &&
          session.documentService<Counter>().opened.at("asset") == asset, "Asset activation must open and focus the panel");
    asset_editor::activate(session, *editor, {{"node", "selected"}});
    check(session.workspace().consumePanelFocus("probe") && !session.workspace().consumePanelFocus("probe") &&
          session.documentService<Counter>().opened.at("node") == "selected", "Component activation must refocus once");
    bool rejected = false;
    try { asset_editor::activate(session, *editor, {{"asset", "missing"}}); }
    catch (const EditRejection&) { rejected = true; }
    check(rejected && !session.workspace().consumePanelFocus("probe"), "Failed operations must not change focus");
    check(session.edit("diagnostic.provider", {{"id","probe"}}).value.at("valid") == true, "Diagnostic extension");
    check(session.edit("plugin.describe").value.at("active") == Json::array({"probe","extra"}), "Plugin list");
    int count = 0;
    for (const auto* invalid : {R"(["unknown"])", R"(["probe","probe"])", R"(["extra"])",
            R"([{"id":"probe","enabled":0}])", R"([{"id":"probe","invalid":1}])", R"({"probe":1})",
            R"([{"id":"probe","config":{"fail":true}}])"}) {
        const auto candidate = project(root, ("invalid" + std::to_string(++count)).c_str(), Json::parse(invalid));
        change(candidate);
        check(&session.context()==primary.get() && active(session) && session.documentService<Counter>().count==6,
              "Invalid candidate replaced the active session");
    }
    check(log == std::vector<std::string>{"+probe","+extra","+probe","-probe"}, "Partial install not unwound");
    auto old = session.documents().at(primary->documentId()).edits;
    const auto projectFile = primary->project().file;
    std::weak_ptr<EditorContext> lease = primary;
    primary.reset();
    change(disabled);
    check(!lease.expired(), "Retained service lost its document");
    check(!old->current("probe.add") && !old->current("plugin.describe"), "Detached service still executed");
    old.reset();
    check(lease.expired(), "Detached document leaked");
    check(log == std::vector<std::string>{"+probe","+extra","+probe","-probe","-extra","-probe"}, "Reverse shutdown");
    check(!session.workspace().snapshot()["panels"].contains("probe") && !session.viewportOverlays().contains("probe")
          && !session.edits().registry().find("probe.add") && session.plugins().panels().empty()
          && session.plugins().windowGroups().empty() && !session.assetEditors().forComponent("azure.probe")
          && !session.assetEditors().find("unknown", destination), "Plugin leaked");
    bool missing = false;
    try { session.documentService<Counter>(); } catch (const std::exception&) { missing = true; }
    check(missing && !session.edit("diagnostic.provider", {{"id","probe"}}), "Inactive provider");
    change(EditorContext::openProject(projectFile));
    check(active(session) && session.edit("probe.add").value == 3, "Stale state after remount");
}

void packages(const fs::path& root) {
    std::vector<std::string> events;
    EditorPluginRegistry catalog;
    for (std::string id : {"probe", "extra", "unity_import"}) {
        ExtensionDescriptor entry{id};
        if (id == "extra") entry.dependencies={"probe"};
        catalog.registerFactory(entry,[&,id]{return std::make_unique<Probe>(events,id);});
    }
    check(catalog.descriptors().back().id=="unity-import","Factory aliases must be canonical");
    auto context=project(root,"managed",Json::parse(R"([{"id":"probe","enabled":false,"config":{"step":5}}])"));
    EditorSession session(context,catalog);
    const auto file=context->project().file;
    const auto read=[&] { return Json::parse(std::ifstream(file)); };
    const auto original=read();
    check(editorPackageId("animator_graph")=="animator-graph" && editorPackageId("audio_mixer")=="audio-mixer",
          "Accept historical spellings");
    bool duplicate=false;
    try { catalog.registerFactory({"unity-import"},[&] {return std::make_unique<Probe>(events,"other");}); }
    catch (const std::runtime_error&) { duplicate=true; }
    check(duplicate,"Aliases must not register twice");
    const auto toggle=[&](std::string id,bool enabled) {
        auto result=session.edit("package.set",{{"id",id},{"enabled",enabled}});
        session.pollTasks();
        return bool(result);
    };
    check(!toggle("extra",true) && read()==original,"Reject missing dependencies before writing");
    check(bool(session.edit("node.create",{{"id","unsaved-scene-edit"}})),"Prepare unsaved scene");
    const auto content=context->documentContent();
    check(toggle("probe",true) && session.edit("probe.add").value==5,"Restore disabled settings");
    check(session.plugins().windowGroups().at("General") == std::vector<std::string>{"probe"},
          "Undeclared panels must be available in General");
    check(context->documentContent()==content && context->dirty() && context->undoCount()>0,
          "Hot installation preserves the authored scene and undo history");
    auto old=session.documents().at(context->documentId()).edits;
    check(toggle("extra",true) && !old->current("probe.add"),"Invalidate borrowed command lists");
    const auto both=read();
    check(!toggle("probe",false) && read()==both,"Reject required plugin removal");
    check(toggle("extra",false) && toggle("probe",false),"Unload in reverse dependency order");
    check(!session.workspace().offered("probe") && !session.edits().registry().find("probe.add") &&
          !session.viewportOverlays().contains("probe"),"Remove commands, menus and overlays");
    check(read().at("plugins").at(0).at("config").at("step")==5,"Preserve package options");
    auto external=read();
    external["plugins"]=Json::array({"unity_import"});
    std::ofstream(file)<<external;
    check(!toggle("probe",true) && read()==external,"Respect external changes");
    EditorSession legacy(context,catalog);
    const auto report=legacy.edit("package.list").value;
    check(report["active"]==Json::array({"unity-import"}) && !report["warnings"].empty(),"Migration hint");
    check(bool(legacy.edit("package.set",{{"id","unity-import"},{"enabled",false}})),"Disable legacy package");
    legacy.pollTasks();
    check(read().dump().find("unity_import")==std::string::npos,"Write canonical ID");
    auto failed=project(root,"broken",Json::parse(R"([{"id":"probe","enabled":false,"config":{"fail":true}}])"));
    EditorSession broken(failed,catalog);
    auto before=Json::parse(std::ifstream(failed->project().file));
    check(!broken.edit("package.set",{{"id","probe"},{"enabled",true}}) &&
          Json::parse(std::ifstream(failed->project().file))==before,"Rollback failed factory");
    for (const auto& config : {Json{{"category", "Invalid"}}, Json{{"category", "Effects"}, {"panel", "absent"}}}) {
        auto invalid = project(root, config.at("category").get_ref<const std::string&>().c_str(),
                               Json::array({{{"id", "probe"}, {"config", config}}}));
        bool rejected = false;
        try { EditorSession candidate(invalid, catalog); }
        catch (const std::invalid_argument&) { rejected = true; }
        check(rejected, "Invalid category or foreign panel must be rejected");
    }
}
}
int main() try {
    const auto root = fs::temp_directory_path() / ("editor-plugins-" + newDocumentIdentity());
    exercise(root);
    packages(root);
    panelInput(root);
    fs::remove_all(root);
    std::cout << "Editor plugin activation, services, rollback and teardown passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
