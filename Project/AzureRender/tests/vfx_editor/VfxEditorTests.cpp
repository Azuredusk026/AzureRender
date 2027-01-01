#include "plugins/vfx_editor/VfxEditorPlugin.hpp"
#include "plugins/vfx_editor/EmitterPreview.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPlugins.hpp"
#include "editor/shell/AssetEditorActions.hpp"
#include "scene/ParticlePose.hpp"
#include "assets/image/ImageEncoder.hpp"
#include <fstream>
#include <iostream>

using namespace azurerender;
using namespace azurerender::vfx_editor;
namespace fs = std::filesystem;
namespace {
void check(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }

fs::path project(const fs::path& dir, bool enabled) {
    Project::create(dir,"VFX");
    const auto file = dir/"project.azureproject";
    auto manifest = Json::parse(std::ifstream(file));
    manifest["startupScene"] = "assets:/test.azurelevel";
    if (enabled) manifest["plugins"] = {"vfx-editor"};
    std::ofstream(file) << manifest.dump(2);
    const unsigned char colors[] = {255,0,0,255,0,0,255,255};
    writeRgba8Png(dir/"assets"/"tiles.png",2,1,colors);
    std::ofstream(dir/"assets"/"test.azurelevel") << R"({
        "schemaVersion":1,"id":"vfx-test","sceneType":"sample",
        "resources":[{"id":"shape","asset":"engine:/assets_public/scene_inspector/assets/cube.gltf"}],
        "nodes":[{"id":"block","resourceId":"shape","components":{}}]
    })";
    return file;
}

void exercise(const fs::path& root) {
    EditorPluginRegistry catalog;
    registerPlugin(catalog);
    const auto file = project(root/"on",true);
    auto context = EditorContext::openProject(file);
    EditorSession session(context,catalog);
    session.setRecentProjectsPath(root/"recent.json");
    const auto edit = [&](const std::string& name, Json args=nullptr, std::string merge={}) {
        if (args.is_null()) args = Json::object();
        auto result = session.edit(name,args,merge);
        if (!result) throw std::runtime_error(name+" "+result.diagnostics.dump());
        return result.value;
    };
    check(session.viewportOverlays().contains("vfx-emitter"),"Emitter overlay missing");
    check(session.plugins().windowGroups().at("Effects")==std::vector<std::string>{"vfx-editor"} &&
          session.plugins().panels().at(0)->title()=="Particle System","Particle System window");
    const auto* editor = session.assetEditors().forComponent(Emitter::kTypeId);
    check(editor && editor->openButtonLabel=="Open in Particle System" && editor->panelId=="vfx-editor" &&
          editor->createOperation.empty(),"Particle component registration");
    check(!session.edit(editor->openOperation,{{"node","block"}}) && !edit("vfx.describe")["canAttach"].get<bool>(),
          "Incompatible mesh should not offer attachment");
    check(!session.edit("vfx.attach"),"Static cube accepted as a rigid pool");
    edit("node.select",{{"indices",Json::array()}});
    check(!edit("vfx.describe")["canAttach"].get<bool>() && !session.edit("vfx.attach"),"An empty selection cannot attach");
    edit("node.create",{{"id","spark"}});
    const auto empty = context->documentContent();
    check(edit("vfx.describe")["canAttach"] && !session.edit("vfx.attach",{{"node","stale"}}),"Attachment guard");
    edit("vfx.attach",{{"node","spark"}});
    const auto attached = edit("vfx.describe");
    check(attached["node"]=="spark" && attached["capacity"]==24 && context->selectedNode()->visible &&
          context->assets().resolve(attached.at("asset")).extension()==".gltf" && !session.edit("vfx.attach"),
          "Attach must supply a pool and keep the existing object");
    edit("history.undo");
    check(context->documentContent()==empty && !emitter(context->selectedNode()),"Attach should undo the model and component");
    edit("history.redo");
    edit("node.select",{{"id","block"}});
    asset_editor::activate(session,*editor,{{"node","spark"}});
    check(context->selectedNode()->id=="spark" && session.workspace().consumePanelFocus("vfx-editor") &&
          edit("vfx.describe")["asset"]==attached["asset"],"Inspector should select the correct emitter and pool");
    edit("node.select",{{"indices",{0,1}}});
    check(!edit("vfx.describe")["canAttach"].get<bool>() && !session.edit("vfx.attach"),"Ambiguous target");
    edit("history.undo");
    edit("history.undo");
    edit("vfx.create",{{"id","jet"}});
    auto first = edit("vfx.describe");
    check(first.at("capacity")==24 && first.at("fields").at("atlasFrames")==8,"Generated pool size");
    const auto saved = context->documentContent();
    const auto history = context->undoCount();
    edit("vfx.patch",{{"fields",{{"rate",20}}}},"rate");
    edit("vfx.patch",{{"fields",{{"rate",30}}}},"rate");
    session.edits().endContinuousEdit();
    check(context->undoCount()==history+1,"Continuous edit did not merge");
    edit("history.undo");
    check(context->documentContent()==saved,"Parameter undo");
    edit("history.redo");
    check(edit("vfx.describe")["fields"]["rate"]==30,"Parameter redo");
    for (const auto& fields : std::vector<Json>{{{"lifetime",0}},{{"sizeMin",42}},{{"atlasFrames",3}},
            {{"rate",0},{"count",25}},{{"birthSource","missing"}},{{"displacementClip",3}}})
        check(!session.edit("vfx.patch",{{"fields",fields}}),"Invalid pool edit");
    edit("vfx.patch",{{"fields",{{"acceleration",{0,-2,0}},{"speedMin",1},{"speedMax",3},
        {"lifetime",1.5},{"grow",.1},{"shrink",.15},{"fadeIn",.08},{"fadeOut",.18}}}});
    const auto lines = [&] {
        return session.viewportOverlays().collect({*context,session.viewportView()},
            {{"vfx-emitter","selected"}},{"jet"});
    };
    check(lines().size()==15,"Box or direction arrow missing");
    edit("vfx.patch",{{"fields",{{"direction",{0,0,0}}}}});
    check(lines().size()>80,"Sphere overlay");
    const auto before = context->documentContent();
    auto pool = first["pool"];
    pool["geometry"] = "octahedron";
    pool["keys"] = Json::parse(R"([{"time":0,"size":0.2,"color":[1,0,0,1]},
       {"time":0.5,"size":2,"color":[0,1,0,1]},{"time":1,"size":0.1,"color":[0,0,1,0]}])");
    pool["frames"] = 9;
    edit("vfx.pool",{{"pool",pool}});
    const auto expected = edit("vfx.describe")["pool"];
    check(pool.at("keys").size()==3 && expected==Pool::parse(pool).encode(),"Key round trip");
    const auto geometry = loadGltfAsset(context->scene().resources.back().path.u8string());
    check(geometry.jointNodes.size()==24*9 && geometry.vertexColors.at(4*6)[1]==1.F &&
          geometry.vertices.at(4*6).position[1]==1.F,"Baked colour or size missing from native geometry");
    auto malformed = pool;
    malformed["keys"][1]["time"]=0;
    check(!session.edit("vfx.pool",{{"pool",malformed}}),"Coincident keys");
    malformed = pool;
    malformed["slots"]=4096;
    check(!session.edit("vfx.pool",{{"pool",malformed}}),"Root budget");
    edit("history.undo");
    check(context->documentContent()==before,"Pool undo");
    edit("history.redo");
    edit("vfx.patch",{{"fields",{{"billboard",false},{"alignDirection",true}}}});
    const auto frozen = context->documentContent();
    const auto* source = session.plugins().service<ISceneViewSource>();
    check(source && !source->sceneSample().scene,"Idle preview claimed the scene");
    edit("vfx.preview",{{"action","play"}});
    auto& preview = session.documentService<Preview>();
    preview.tick(*context,.2);
    edit("vfx.preview",{{"action","pause"}});
    preview.tick(*context,.1);
    check(preview.seconds()==.2,"Pause advanced the clock");
    edit("vfx.preview",{{"action","step"},{"seconds",.3}});
    check(preview.seconds()==.5,"Step duration");
    const auto frame = source->sceneSample();
    const auto& sample = *emitter(&frame.scene->nodes.back());
    auto pose = bindAnimationPose(geometry), reference = pose;
    sampleParticlePose(sample,geometry,pose,1234,2,scene::identityMatrix(),{0,0,1},{0,1,0});
    sampleParticlePose(*emitter(context->selectedNode()),geometry,reference,.5,2,
                       scene::identityMatrix(),{0,0,1},{0,1,0});
    check(reference.jointMatrices==pose.jointMatrices,"Controlled clock differs from native pool");
    check(edit("vfx.describe")["liveFullDetail"]==16,"Live pool count");
    edit("vfx.preview",{{"action","reset"}});
    check(!preview.running() && !preview.seconds() && edit("vfx.describe")["liveFullDetail"]==1,"Reset");
    edit("vfx.preview",{{"action","release"}});
    check(!source->sceneSample().scene && context->documentContent()==frozen,"Preview leaked into scene");
    const auto expectedFields = edit("vfx.describe")["fields"];
    edit("document.save");
    edit("document.reload");
    edit("node.select",{{"id","jet"}});
    auto restored = edit("vfx.describe");
    check(restored["pool"]==expected && restored["fields"]==expectedFields &&
          restored["fields"]["alignDirection"] && !context->dirty(),"Saved pool not restored");
    Pool atlas;
    atlas.columns=2;
    atlas.texture="assets:/tiles.png";
    atlas.frames=2;
    atlas.slots=4;
    edit("vfx.create",{{"id","tiles"},{"pool",atlas.encode()}});
    const auto tiles = loadGltfAsset(context->scene().resources.back().path.u8string());
    check(tiles.jointNodes.size()==8 && tiles.vertices[0].texcoord[0]==0 &&
          tiles.vertices[4].texcoord[0]==.5F,"Atlas UV tiles");
    edit("vfx.patch",{{"fields",{{"rate",0},{"count",4},{"period",2}}}});
    edit("vfx.preview",{{"action","seek"},{"seconds",1.25}});
    check(edit("vfx.describe")["firstFrame"]==1 && edit("vfx.describe")["liveFullDetail"]==4,"Burst atlas frame");
    edit("document.save");
    session.requestProject(EditorContext::openProject(project(root/"off",false)));
    session.pollTasks();
    check(!session.viewportOverlays().contains("vfx-emitter") && !session.edits().registry().find("vfx.patch")
        && !session.plugins().service<ISceneViewSource>() && session.plugins().panels().empty(),"Unload residue");
}
}
int main() try {
    const auto root = fs::temp_directory_path()/("vfx-"+newDocumentIdentity());
    check(fs::create_directory(root),"Cannot create test directory");
    exercise(root);
    fs::remove_all(root);
    std::cout << "VFX: emitter, sampled pools, transport, history, persistence, isolation passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr<<error.what()<<'\n';
    return 1;
}
