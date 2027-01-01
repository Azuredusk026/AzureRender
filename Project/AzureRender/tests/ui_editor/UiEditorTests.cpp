#include "plugins/ui_editor/UiEditorPlugin.hpp"
#include "plugins/ui_editor/UiDocument.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPlugins.hpp"
#include "editor/shell/AssetCreation.hpp"
#include "editor/shell/AssetEditorActions.hpp"

#include <fstream>
#include <iostream>

using namespace azurerender;
using namespace azurerender::ui_editor;
namespace {
namespace fs = std::filesystem;
void check(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
void write(const fs::path& path, const std::string& data) { std::ofstream(path, std::ios::binary) << data; }

const std::string source =
    "\xef\xbb\xbf<?xml version='1.0'?>\r\n<rml><head><link type='text/rcss' href='hud.rcss' />"
    "<style>/* } */ body { font-family: AzureGame; }</style></head>\r\n"
    "<body><!-- author --><div id='group'><span>Untouched &amp; exact</span>"
    "<button  data-action = 'go' id='go' class=\"btn\" data-bind='caption'>Go</button></div>"
    "<div id='empty' /><input disabled type='text' /></body></rml>\r\n";
const std::string styles =
    "/* title */\r\n#go { color: #ffffff; width : /* unit */ 80px ; }\r\n"
    "@media (min-width: 600px) { .btn { height: 45px; } }\r\n"
    "@keyframes fade { from { opacity: 0; } to { opacity: 1; } }\r\n";

std::shared_ptr<EditorContext> create(const fs::path& dir, bool active) {
    fs::create_directories(dir);
    fs::copy("tests/ui_editor/fixtures/hud", dir, fs::copy_options::recursive);
    const auto file = dir / "project.azureproject";
    auto doc = Json::parse(std::ifstream(file));
    doc["plugins"] = Json::array({{{"id", "ui-editor"}, {"enabled", active},
                                    {"config", {{"document", "assets:/hud.rml"}}}}});
    write(file, doc.dump());
    write(dir / "assets/hud.rml", source);
    write(dir / "assets/hud.rcss", styles);
    return EditorContext::openProject(file);
}

void assetWorkflow(const fs::path& root) {
    EditorPluginRegistry catalog;
    registerPlugin(catalog);
    const auto folder = root / "builder";
    fs::copy("tests/ui_editor/fixtures/hud", folder, fs::copy_options::recursive);
    const auto project = folder / "project.azureproject";
    auto manifest = Json::parse(std::ifstream(project));
    manifest["plugins"] = {"ui-editor"};
    write(project, manifest.dump());
    fs::create_directory(folder / "assets/Menus");
    auto context = EditorContext::openProject(project);
    EditorSession session(context, catalog);
    const auto edit = [&](const std::string& op, Json args = nullptr) {
        if (args.is_null()) args = Json::object();
        const auto result = session.edit(op, std::move(args));
        if (!result) throw std::runtime_error(op + ": " + result.diagnostics.dump());
        return result.value;
    };
    check(!edit("ui.describe").at("loaded").get<bool>(), "Empty builder should not open a scene asset implicitly");
    const auto& groups = session.plugins().windowGroups();
    check(groups.at("UI Toolkit") == std::vector<std::string>{"ui-hierarchy", "ui-palette", "ui-inspector"},
          "UI Toolkit category");
    const auto& editors = session.assetEditors();
    const auto* editor = editors.forComponent("azure.game-ui");
    check(editor && editor->panelId == "ui-hierarchy" && editor->openButtonLabel == "Open in UI Builder" &&
          editor->createMenuLabel == "UI Document" && editors.find("ui", "page.RML") == editor &&
          editors.find("ui", "stage.azure2d") != editor, "UI Document registration or extension isolation");
    const auto [id, path] = asset_creation::createRegistered(session, *editor, "assets:/Menus");
    check(path.find("assets:/Menus/") == 0 && !context->dirty() && context->assets().idForPath(path) == id,
          "Creating a UI asset must respect the Project folder and leave the scene untouched");
    const auto original = readSource(context->assets().resolve(id));
    check(!session.edit(editor->createOperation, {{"destination", path}}) &&
          !session.edit(editor->createOperation, {{"destination", "assets:/Menus/../escape.rml"}}) &&
          !session.edit(editor->createOperation, {{"destination", "assets:/bad.rcss"}}) &&
          readSource(context->assets().resolve(id)) == original, "Unsafe destination or silent overwrite");
    asset_editor::activate(session, *editor, {{"asset", id}});
    check(session.workspace().consumePanelFocus("ui-hierarchy") && edit("ui.describe")["document"] == path,
          "Asset double-click did not load the RML");
    asset_editor::activate(session, *editor, {{"node", "hud"}});
    check(edit("ui.describe")["node"] == "hud" && edit("ui.describe")["document"] == "assets:/hud.rml",
          "Inspector did not resolve the path binding");
    edit("ui.insert", {{"kind", "button"}});
    check(!session.edit("ui.open", {{"asset", id}}) && !session.edit("ui.create-and-attach") &&
          edit("ui.describe")["dirty"], "Opening a different asset discarded a draft");
    asset_editor::activate(session, *editor, {{"node", "hud"}});
    check(edit("ui.describe")["dirty"], "Refocusing the same document lost edits");
    edit("history.undo");
    edit("node.select", {{"id", "cube"}});
    const auto before = context->documentContent();
    const auto count = context->undoCount();
    const auto created = edit("ui.create-and-attach", {{"node", "cube"}});
    const auto asset = created.at("asset").get<std::string>();
    const auto rml = context->assets().resolve(asset);
    check(fs::is_regular_file(rml) && created["node"] == "cube" && !document(session).dirty() &&
          context->componentData("cube", "azure.game-ui").at("asset") == asset &&
          context->undoCount() == count + 1, "Create and attach must be one scene edit");
    edit("history.undo");
    check(context->documentContent() == before && fs::exists(rml) && edit("ui.describe")["node"] == "",
          "Undo should unbind the indexed file");
    edit("history.redo");
    check(edit("ui.describe")["node"] == "cube", "Binding did not follow redo");
    check(!session.edit("ui.attach", {{"node", "cube"}, {"asset", id}}), "Replaced a bound UI silently");
    const auto protectedFile = folder / "assets/Menus/Rejected.rml";
    check(!session.edit("ui.create-and-attach", {{"node", "cube"}, {"destination", "assets:/Menus/Rejected.rml"}}) &&
          !asset_creation::occupied(protectedFile) && edit("ui.describe")["asset"] == asset,
          "A rejected attachment must keep the original document and leave no asset or sidecar");
    edit("node.select", {{"indices", Json::array()}});
    const auto empty = edit("ui.create-and-attach");
    check(!empty.at("node").get<std::string>().empty() && empty.at("asset") != asset &&
          context->selectedNode()->resourceId.empty(), "No-selection creation requires a new empty object");
    edit("history.undo");
    edit("document.save");
    auto reopened = EditorContext::openProject(project);
    EditorSession other(reopened, catalog);
    asset_editor::activate(other, *other.assetEditors().forComponent("azure.game-ui"), {{"node", "cube"}});
    check(document(other).files().path == rml && !document(other).dirty(), "Reopen by UUID from the Inspector");
    edit("node.create", {{"id", "empty"}});
    edit("component.add", {{"type", "azure.game-ui"}});
    edit("ui.insert", {{"kind", "text"}});
    check(!session.edit("ui.open", {{"node", "empty"}}) && document(session).dirty(),
          "An unassigned component must not discard another open document's draft");
    edit("history.undo");
    const auto unassigned = edit("ui.open", {{"node", "empty"}});
    check(!unassigned["loaded"].get<bool>() && unassigned["document"] == "",
          "An unassigned component should show the empty builder");
    edit("ui.open", {{"asset", id}});
    check(edit("ui.attach", {{"node", "empty"}, {"asset", id}})["node"] == "empty" &&
          edit("ui.describe")["node"] == "empty", "Attach an existing file to an unassigned UI Document");
}

void exercise(const fs::path& root) {
    EditorPluginRegistry catalog;
    ui_editor::registerPlugin(catalog);
    auto context = create(root / "editor", true);
    auto off = create(root / "off", false);
    const auto rml = root / "editor/assets/hud.rml";
    const auto css = rml.parent_path() / "hud.rcss";
    EditorSession session(context, catalog);
    session.setRecentProjectsPath(root / "recent.json");
    auto edit = [&](const std::string& name, Json args = nullptr) {
        if (args.is_null()) args = Json::object();
        auto result = session.edit(name, std::move(args));
        if (!result) throw std::runtime_error(name + ": " + result.diagnostics.dump());
        return result.value;
    };
    auto& doc = document(session);
    check(doc.model() && !doc.dirty() && doc.model()->sources().rml == source, "source load");
    for (const auto* panel : {"ui-hierarchy","ui-palette","ui-inspector"}) {
        check(session.workspace().offered(panel) && !session.workspace().visible(panel), "Plugin tools start closed");
        session.workspace().setVisible(panel,true);
        check(session.workspace().visible(panel), "Registered tools can be opened");
    }
    edit("ui.save");
    check(readSource(rml) == source && readSource(css) == styles, "byte-exact roundtrip");
    const auto group = doc.model()->find("group"), go = doc.model()->find("go");
    const auto before = session.edits().version();
    edit("ui.select", {{"id", "go"}});
    edit("ui.patch", {{"attributes", {{"class", "btn primary"}}}, {"text", "A < B & C"}});
    check(doc.dirty() && readSource(rml) == source && !context->dirty(), "document dirty isolation");
    check(session.edits().execute({"stale", "ui.remove", Json::object(), before}).status == EditStatus::Stale, "version check");
    check(!session.edit("ui.move", {{"key", group}, {"parent", go}}), "cycle");
    check(!session.edit("ui.patch", {{"attributes", {{"id", "group"}}}}), "duplicate id");
    check(!session.edit("ui.patch", {{"key", group}, {"text", "oops"}}), "mixed text");
    check(!session.edit("ui.open", {{"document", "assets:/hud.rml"}}), "dirty open");
    edit("history.undo");
    check(!doc.dirty() && doc.selection() == go, "undo to clean");
    edit("history.redo");
    check(doc.model()->text(go) == "A < B & C", "text and redo");
    edit("ui.rule", {{"href", "hud.rcss"}, {"selector", "#go"}, {"styles", {{"width", "128px"}}}});
    edit("ui.save");
    auto expected = source;
    expected.replace(expected.find("\"btn\""), 5, "\"btn primary\"");
    expected.replace(expected.find(">Go<"), 4, ">A &lt; B &amp; C<");
    auto newCss = styles;
    newCss.replace(newCss.find("80px"), 4, "128px");
    check(readSource(rml) == expected && readSource(css) == newCss, "unrelated bytes or binding changed");
    edit("history.undo");
    check(doc.dirty(), "undo across save");
    edit("history.redo");
    check(!doc.dirty(), "redo to saved state");
    const auto copy = edit("ui.duplicate", {{"key", group}});
    const auto duplicate = doc.selection();
    check(copy["id"] != "group" && doc.model()->at(duplicate).children.size() == 2 &&
          doc.model()->at(duplicate).parent == doc.model()->root() &&
          doc.model()->at(doc.model()->root()).children.at(1) == duplicate, "Copy subtree next to its source");
    const auto& nested = doc.model()->at(doc.model()->at(duplicate).children.back());
    check(nested.get("id") != "go" && !nested.get("id").empty() && nested.get("data-action") == "go" &&
          nested.get("data-bind") == "caption" && nested.get("class") == "btn primary",
          "A duplicate needs unique IDs and original bindings");
    check(!session.edit("ui.duplicate", {{"key", doc.model()->root()}}) &&
          !session.edit("ui.duplicate", {{"generation", doc.generation() - 1}}), "Invalid duplicate target");
    edit("history.undo");
    check(doc.model()->sources().rml == expected && !doc.dirty(), "Undo must restore exact markup");
    edit("history.redo");
    check(doc.selection() == duplicate, "Redo must restore the selected copy");
    edit("history.undo");
    edit("ui.move", {{"key", go}, {"parent", group}, {"before", group + 1}});
    check(doc.model()->at(group).children.front() == doc.model()->find("go"), "reorder");
    edit("ui.move", {{"parent", doc.model()->find("empty")}});
    check(doc.model()->at(doc.selection()).parent == doc.model()->find("empty"), "nest in self-closing tag");
    edit("ui.remove");
    check(doc.model()->find("go") == none, "delete");
    for (int i = 0; i < 3; ++i) edit("history.undo");
    check(!doc.dirty(), "tree restore");
    for (const auto& item : palette()) {
        const auto result = edit("ui.insert", {{"kind", item.kind}, {"parent", group}});
        check(result["tag"] == item.tag, "palette tag");
        edit("history.undo");
    }
    edit("ui.insert", {{"kind", "button"}, {"parent", group}});
    write(css, "/* disk */");
    check(!session.edit("ui.save") && readSource(rml) == expected && readSource(css) == "/* disk */", "external edit overwritten");
    write(css, newCss);
    edit("ui.save");
    edit("ui.open", {{"document", "assets:/hud.rml"}});
    check(doc.model()->find("button-1") != none && !context->canUndo(), "reopen and retire old history");
    check(!session.edit("ui.open", {{"document", "assets:/../file.rml"}, {"create", true}}), "escaped mount");
    edit("ui.open", {{"document", "assets:/new.rml"}, {"create", true}});
    edit("ui.insert", {{"kind", "text"}});
    edit("ui.save");
    check(readSource(rml.parent_path() / "new.rml") == doc.model()->sources().rml, "new document");
    auto stale = session.documents().at(context->documentId()).edits;
    session.requestProject(off);
    session.pollTasks();
    check(session.plugins().panels().empty() && !stale->current("ui.save") &&
          !session.edits().registry().find("ui.patch"), "plugin teardown");
}

void syntax() {
    const UiDocumentModel form({"<rml><body><div id='group'><label for='name'>Title</label>"
        "<input id='name' data-bind='name'/></div><div id='name-copy'/></body></rml>", {}});
    const UiDocumentModel copy(form.duplicate(form.find("group")));
    const auto& children = copy.at(copy.find("group-copy")).children;
    check(children.size() == 2 && copy.at(children.front()).get("for") == "name-copy-2" &&
          copy.at(children.back()).get("id") == "name-copy-2" && copy.at(children.back()).get("data-bind") == "name",
          "Duplicate must remap label targets, skip existing IDs and preserve data bindings");
    for (auto bad : {"<rml><body><div></body></rml>", "<rml><body><!-- open</body></rml>",
                     "<rml><body style='color: red; invalid'></body></rml>"}) {
        bool rejected = false;
        try { UiDocumentModel doc({bad, {}}); } catch (const std::invalid_argument&) { rejected = true; }
        check(rejected, "invalid markup accepted");
    }
    bool rejected = false;
    try { UiDocumentModel doc({source, {{"hud.rcss", "div { color: red;"}}}); }
    catch (const std::invalid_argument&) { rejected = true; }
    check(rejected, "invalid stylesheet accepted");
}
} // namespace

void verifyLayout(const std::filesystem::path&);

int main() try {
    auto root = fs::temp_directory_path() / ("ui-editor-" + newDocumentIdentity());
    syntax();
    fs::create_directories(root);
    assetWorkflow(root);
    exercise(root);
    verifyLayout(root);
    fs::remove_all(root);
    std::cout << "UI model, commands, history, save and plugin lifecycle passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
