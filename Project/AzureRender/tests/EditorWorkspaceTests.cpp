#include "editor/EditorWorkspace.hpp"
#include "editor/EditorSession.hpp"
#include "ui/AppChrome.hpp"
#include "ui/localization/Localization.hpp"
#include "editor/shell/DeveloperToolsPreference.hpp"
#include "editor/shell/CommandSearch.hpp"
#include "editor/shell/EditorChrome.hpp"
#include "editor/shell/StudioStatus.hpp"
#include <iostream>
#include <cmath>
#include "editor/EditorCameraController.hpp"
#include <fstream>
#include <stdexcept>
#include <cstdlib>
using namespace azurerender;
void check(bool value,const char* text){if(!value)throw std::runtime_error(text);}
int main(){try{
#ifdef _WIN32
 const auto* previous=_wgetenv(L"AZURERENDER_EDITOR_CONFIG");const std::wstring saved=previous?previous:L"";
 const auto unicode=std::filesystem::temp_directory_path()/std::filesystem::u8path(u8"用户设置 🌟");
 _wputenv_s(L"AZURERENDER_EDITOR_CONFIG",unicode.c_str());
 const auto resolved=EditorWorkspace::configDirectory();_wputenv_s(L"AZURERENDER_EDITOR_CONFIG",saved.c_str());
 check(resolved==unicode,"Environment configuration paths preserve Unicode");
#endif
 EditorViewportInput focus;focus.frameRequested=true;focus.frameTarget={4,2,-3};
 std::array<float,3> camera={0,0,0},target={0,0,0};
 check(EditorCameraController::apply(focus,camera,target),"Focus command must move camera");
 check(target[0]==4 && target[2]==-3 && camera[2]>target[2],"Focus selected world coordinates");
 check(ui::toolbarGroupStart(1280,100,400,200)>=100,"Run controls preserve left action space");
 check(ui::toolbarGroupStart(800,180,400,220)==180,"Narrow toolbar reserves publish space before centering");
 {
  CommandSearch search;
  for (const auto language : {ui::Language::English, ui::Language::TraditionalChinese, ui::Language::Chinese}) {
   ui::setLanguage(language);
   search.clear();
   search.add(PaletteKind::Asset, "asset-id", "Backup", "assets:/save-scene-backup");
   search.add(PaletteKind::Command, "document.save", "保存场景");
   search.add(PaletteKind::Node, "node-id", "一乙");
   for (const auto* query : {"保场", "儲場", "SV scn", "document.save"}) {
    search.filter(query);
    check(search.size() && search.at(0).id=="document.save", "Bilingual command ranks before a path");
    check(ui::language()==language, "Searching the other language keeps the interface language");
   }
   search.filter("丙");
   check(!search.size(), "A Han character cannot match bytes split across other characters");
   search.filter("asset-id");
   check(search.size()==1 && search.at(0).kind==PaletteKind::Asset, "Find a resource by stable ID");
  }
 }
 EditorWorkspace workspace;
 for (const auto* id : {"story-writing","animator-graph","material-graph","ui-builder","ui-hierarchy"})
  check(EditorWorkspace::defaultDockAnchor(id)=="viewport","Wide panels share the Scene dock");
 for (const auto* id : {"animation","audio-mixer"})
  check(EditorWorkspace::defaultDockAnchor(id)=="assets","Mixer and timeline share the Project dock");
 for (const auto* id : {"inspector","ui-inspector","ui-palette","outliner","custom-panel"})
  check(EditorWorkspace::defaultDockAnchor(id).empty(),"Existing slots are independent of authoring defaults");
 check(!workspace.offered("npr-study") && workspace.offered("settings"), "Menu and palette share project visibility");
 check(workspace.panels().size()==14,"Standard panels and workbench tools registered");
 check(!workspace.visible("render-graph") && !workspace.visible("workbench-presets"),
       "Default layout must leave graph capture inactive");
 check(!workspace.visible("settings"),"Settings extension is closed by default");
 {
  const auto log = studio::LogSummary::from({"[12][error][editor][code=5] failed",
      "[13][warning][loader][code=0] warning", "[14][info][editor][code=0] saved\r\nscene"});
  check(log.errors == 1 && log.warnings == 1 && log.text == "saved  scene" &&
        log.level == DiagnosticLevel::Info, "Single-line live console summary with independent counters");
  check(studio::LogSummary::from({}).text.empty(), "Empty status");
  EditorWorkspace standard;
  standard.registerPanel("optional", "Optional");
  standard.setVisible("optional", true);
  standard.requestPanelFocus("optional");
  check(!standard.consumePanelFocus("assets") && standard.consumePanelFocus("optional") &&
        !standard.consumePanelFocus("optional"), "Only the requested tab consumes deferred focus once");
  standard.requestPanelFocus("optional");
  standard.setVisible("optional", false);
  check(!standard.consumePanelFocus("optional"), "A closed tab cannot retain stale focus");
  for (const auto* preset : {"custom", "authoring"}) {
   if (std::string_view(preset) == "authoring") standard.preset(preset);
   std::set<std::string> open;
   for (const auto& panel : standard.panels()) if (panel.visible) open.insert(panel.id);
   check(open == std::set<std::string>{"viewport","outliner","inspector","assets","console"},
         "Four docks and an inactive console tab only");
  }
  for (auto size : {std::array<float,2>{1280,720}, {1600,900}, {1920,1080}, {2560,1440}}) {
   const auto layout = EditorWorkspace::layout(size[0], size[1], 1);
   check(layout.menu == 24 && layout.toolbar == 32 && layout.status == 22,
         "Short windows use the same compact Studio bars");
   check(layout.viewportWidth*layout.viewportHeight >= .6F*size[0]*size[1], "Default viewport area");
  }
 }
 check(!workspace.visible("capture")&&!workspace.visible("build")&&!workspace.visible("animation"),"Authoring workspace keeps specialist tools closed until requested");
 workspace.setVisible("settings",true);
 for(float dpi:{1.F,1.5F,2.F})for(auto size:{std::array<float,2>{1920,1080},std::array<float,2>{1280,720}}){
  auto layout=EditorWorkspace::layout(size[0],size[1],dpi);
  check(layout.menu==24*dpi && layout.toolbar==32*dpi && layout.status==22*dpi,"Scaled dock reservations");
  check(layout.viewportWidth>=480 && layout.viewportHeight>=270,"Physical viewport budget");
  check(layout.bottom>=88*dpi,"Content browser must reserve a filter row and visible asset rows");
 }
 auto path=std::filesystem::temp_directory_path()/"azure-workspace-unit";
 std::filesystem::create_directories(path);
 DeveloperToolsPreference optIn(path);
 optIn.save(true);
 check(DeveloperToolsPreference(path).enabled(),"Developer tools preference survives restart");
 optIn.save(false);
 check(!DeveloperToolsPreference(path).enabled(),"Developer tools can be disabled");
 for (const auto& panel : workspace.panels()) {
  ui::setLanguage(ui::Language::English);
  const std::string title=ui::tr(panel.title.c_str());
  ui::setLanguage(ui::Language::TraditionalChinese);
  check(title!=ui::tr(panel.title.c_str()) && title.substr(title.find("###"))=="###"+panel.id,
        "Panel titles translate without changing their docking ID");
 }
 workspace.setVisible("console",false);workspace.save(path);
 EditorWorkspace restored;check(restored.load(path),"Valid workspace loads");check(!restored.visible("console"),"Panel closure persists");check(restored.visible("settings"),"Extension panel persists");
 restored.setVisible("console",true);check(restored.visible("console"),"Window menu restoration");
 auto legacy = workspace.snapshot();
 legacy["version"] = 3;
 legacy["panels"].erase("render-graph");
 legacy["panels"].erase("workbench-presets");
 std::ofstream(path/"workspace.json") << legacy.dump();
 check(restored.load(path) && restored.visible("settings") && !restored.visible("render-graph"),
       "Version 3 keeps saved panel choices with workbench panels closed");
 legacy["preset"] = "workbench";
 std::ofstream(path/"workspace.json") << legacy.dump();
 check(!restored.load(path), "Version 3 cannot declare a newer preset");
 workspace.registerPanel("lighting-tool", "Lighting Tool", false);
 workspace.setProjectDetail("lighting-tool", true);
 workspace.preset("workbench");
 for (const auto* id : {"viewport","outliner","render-graph","workbench-presets","environment",
                        "animation","inspector","lighting-tool"})
     check(workspace.visible(id), "Workbench standard and project tool visibility");
 check(!workspace.visible("assets") && !workspace.visible("console"), "Leave bottom dock for the graph");
 workspace.save(path);
 restored.registerPanel("lighting-tool", "Lighting Tool", false);
 check(restored.load(path) && restored.snapshot() == workspace.snapshot(), "Workbench version 4 round trip");
 auto missing = workspace.snapshot();
 missing["panels"].erase("render-graph");
 std::ofstream(path/"workspace.json") << missing.dump();
 check(!restored.load(path), "Version 4 requires both standard workbench panels");
 auto context = std::make_shared<EditorContext>(SceneDocument::fromAsset("tool.gltf"), path/"view.azscene");
 EditorSession session(context);
 check(EditorChrome::windowTitle(*context) == "Azure Studio", "Single brand without a project");
 const auto original = context->documentVersion();
 const auto initialCamera = session.edit("viewport.describe").value;
 check(session.edit("viewport.orientation", {{"axis", "+X"}}) && session.consumeViewportViewChange() &&
       session.edit("viewport.describe").value != initialCamera, "Orient the editing camera");
 check(session.edit("viewport.reset-view") && session.consumeViewportViewChange() &&
       session.edit("viewport.describe").value == initialCamera && context->documentVersion() == original &&
       !context->dirty(), "Reset View restores the camera without editing the scene");
 const auto openSettings = session.edit("workspace.panel", {{"id","settings"},{"visible",true}});
 check(openSettings && openSettings.version == original && session.workspace().visible("settings"),
       "Opening settings keeps the document version");
 check(bool(session.edit("history.undo")) && !session.workspace().visible("settings") &&
       context->documentVersion() == original, "Undoing a panel toggle keeps the document version");
 check(bool(session.edit("history.redo")) && session.workspace().visible("settings") &&
       context->documentVersion() == original, "Redoing a panel toggle keeps the document version");
 check(bool(session.edit("workspace.preset", {{"id","workbench"}})) && session.consumeWorkspaceChange() &&
       session.workspace().visible("render-graph"), "Workspace operation reaches the same state as the menu");
 check(!session.edit("workspace.preset", {{"id","unknown"}}) && !session.edit("workspace.panel", {{"id","unknown"},{"visible",false}}),
       "Reject unknown preset and panel IDs");
 check(bool(session.edit("workspace.panel", {{"id","render-graph"},{"visible",false}})) &&
       !session.workspace().visible("render-graph"), "Close the graph through the service");
 check(bool(session.edit("history.undo")) && session.workspace().visible("render-graph"), "Undo the close");
 check(bool(session.edit("history.undo")) && session.workspace().presetId()=="custom", "Undo preset");
 check(bool(session.edit("history.redo")) && bool(session.edit("workspace.reset")) &&
       !session.workspace().visible("render-graph"), "Reset closes graph capture");
 check(bool(session.edit("history.undo")) && session.workspace().visible("render-graph") &&
       !context->dirty() && !context->undoCount() && context->documentVersion() == original,
       "Layout history must preserve scene content and version");
 const EditRequest addNode{"add", "node.create", {{"id","lamp"}}, original, {}};
 check(bool(session.edits().execute(addNode)) && context->dirty() && context->documentVersion() != original,
       "A pending scene edit stays valid across window changes");
 check(bool(session.edit("history.undo")) && context->documentVersion().contentHash == original.contentHash &&
       session.edits().execute(addNode).status == EditStatus::Stale,
       "Undoing a scene edit invalidates its old base version even after restoring the same content");
 workspace.reset();
 std::ofstream(path/"layout.ini")<<"[Docking][Data]\nDockSpace ID=0x1234\n";
 workspace.save(path);check(restored.load(path),"Saved docking data loads");
 std::ofstream(path/"layout.ini")<<"[Docking][Data]\ncorrupt docking data\n";
 check(!restored.load(path),"Corrupt docking data rejected even with valid header");
 check(restored.visible("console"),"Corrupt docking data restores defaults");
 std::ofstream(path/"workspace.json")<<"{invalid";
 check(!restored.load(path),"Corrupt state rejected");check(restored.visible("console"),"Corrupt state uses defaults");
 std::ofstream(path/"workspace.json")<<"{\"version\":999,\"panels\":{}}";
 check(!restored.load(path),"Future version rejected");
 restored.reset();check(restored.visible("viewport"),"Reset restores viewport");
 const auto screen=EditorWorkspace::ndcToScreen(.25F,-.6F);
 check(std::abs(screen[0]-.625F)<1e-6F && std::abs(screen[1]-.2F)<1e-6F,"Vulkan positive viewport Y");
 std::filesystem::remove(path/"workspace.json");std::filesystem::remove(path/"layout.ini");std::filesystem::remove(path);
 std::cout<<"Editor workspace: passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
