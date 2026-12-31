#include "plugins/ui_editor/UiEditorPlugin.hpp"
#include "plugins/ui_editor/UiDocument.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPlugins.hpp"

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
    exercise(root);
    verifyLayout(root);
    fs::remove_all(root);
    std::cout << "UI model, commands, history, save and plugin lifecycle passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
