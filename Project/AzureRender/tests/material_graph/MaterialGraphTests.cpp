#include "plugins/material_graph/MaterialGraphPlugin.hpp"
#include "plugins/material_graph/GraphDocument.hpp"
#include "plugins/material_graph/GraphFiles.hpp"
#include "plugins/material_graph/ViewportTools.hpp"
#include "assets/image/ImageEncoder.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPlugins.hpp"
#include "editor/shell/AssetCreation.hpp"
#include "editor/shell/AssetEditorActions.hpp"
#include <chrono>
#include <future>
#include <iostream>
#include <memory>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

using namespace azurerender;
using namespace azurerender::material_graph;
namespace {
void check(bool ok,const char* message) { if (!ok) throw std::runtime_error(message); }

fs::path project(const fs::path& root,bool enabled) {
    Project::create(root,"Materials");
    const auto file=root/"project.azureproject";
    auto doc=Json::parse(std::ifstream(file));
    doc["startupScene"]="assets:/test.azurelevel";
    if (enabled) doc["plugins"]={"material-graph"};
    std::ofstream(file)<<doc.dump(2);
    const unsigned char pixels[]{255,0,0,255,0,0,255,255};
    writeRgba8Png(root/"assets"/"tiles.png",2,1,pixels);
    std::ofstream(root/"assets"/"test.azurelevel") << R"({
        "schemaVersion":1,"id":"material-test","sceneType":"sample",
        "resources":[{"id":"shape","asset":"engine:/assets_public/scene_inspector/assets/cube.gltf"}],
        "nodes":[{"id":"block","resourceId":"shape","components":{}},
            {"id":"box","components":{
                "azure.transform":{"type":"azure.transform","version":1,"data":{"translation":[12,2,1]}},
                "azure.post-process":{"type":"azure.post-process","version":1,"data":{
                    "shape":1,"enabled":true,"center":[0,0,4],"halfExtents":[1,2,3],
                    "blendDistance":0.5,"exposureEv":1,"layer":2}}}},
            {"id":"camera","components":{"azure.camera":{"type":"azure.camera","version":2,"data":{"priority":2}},
                "azure.transform":{"type":"azure.transform","version":1,"data":{"translation":[0,0,4]}}}},
            {"id":"other","components":{"azure.camera":{"type":"azure.camera","version":2,"data":{}}}},
            {"id":"top","components":{"azure.camera":{"type":"azure.camera","version":2,"data":{"priority":7}},
                "azure.camera-output":{"type":"azure.camera-output","version":1,"data":{
                    "renderType":"overlay","baseCamera":"camera","volumeMask":0,"inputCamera":"target"}}}},
            {"id":"target","components":{"azure.camera":{"type":"azure.camera","version":2,"data":{}},
                "azure.camera-output":{"type":"azure.camera-output","version":1,
                    "data":{"renderType":"target-texture","target":"monitor"}}}}
        ]
    })";
    return file;
}

#ifdef _WIN32
void sharedGraphFile(const fs::path& root) {
    const auto file=root/"shared.azmatgraph";
    std::string baseline="original";
    std::ofstream(file,std::ios::binary)<<baseline;
    // A shared reader may keep reading the old version while a new one is published.
    const auto handle=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                                  nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    check(handle!=INVALID_HANDLE_VALUE,"Cannot open a shared graph");
    const std::unique_ptr<void,decltype(&CloseHandle)> shared(handle,&CloseHandle);
    files::Replacement change(file,baseline,"updated");
    change.accept();
    char old[9]{};
    DWORD bytes=0;
    check(ReadFile(handle,old,8,&bytes,nullptr) && bytes==8 && std::string(old)=="original",
          "Shared reader lost its original graph");
    check(baseline=="updated" && files::read(file)==baseline,"Cannot publish with a shared graph reader");

    // A writer is not a reader, even if its handle shares deletion.
    const auto out=CreateFileW(file.c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                               nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    check(out!=INVALID_HANDLE_VALUE,"Cannot open graph writer");
    const std::unique_ptr<void,decltype(&CloseHandle)> writer(out,&CloseHandle);
    bool rejected=false;
    try {
        files::Replacement blocked(file,baseline,"blocked");
        blocked.accept();
    } catch (const fs::filesystem_error&) {
        rejected=true;
    }
    check(rejected && baseline=="updated" && files::read(file)==baseline,"Replaced a graph with an active writer");
}

void busyGraphFile(const fs::path& root) {
    const auto file=root/"busy.azmatgraph";
    std::string baseline="original";
    std::ofstream(file,std::ios::binary)<<baseline;
    // A normal MSVC reader shares reads and writes but can briefly block rename.
    std::ifstream reader(file,std::ios::binary);
    check(reader.is_open(),"Cannot hold graph for reading");
    auto release=std::async(std::launch::async,[input=std::move(reader)]() mutable {
        std::this_thread::sleep_for(std::chrono::milliseconds(125));
        input.close();
    });
    files::Replacement pending(file,baseline,"saved");
    pending.accept();
    release.get();
    check(baseline=="saved" && files::read(file)==baseline,"Save after a transient graph reader");

    std::ifstream held(file,std::ios::binary);
    check(held.is_open(),"Cannot keep graph open");
    bool rejected=false;
    try {
        files::Replacement blocked(file,baseline,"blocked");
        blocked.accept();
    } catch (const fs::filesystem_error&) {
        rejected=true;
    }
    check(rejected && baseline=="saved" && files::read(file)==baseline,"Overwrote a locked graph");
    for (const auto& entry : fs::directory_iterator(root))
        check(entry.path().extension()!=".tmp","Left a graph staging file after a lock");
}
#endif

void exercise(const fs::path& root) {
    EditorPluginRegistry catalog;
    registerPlugin(catalog);
    auto context=EditorContext::openProject(project(root/"on",true));
    EditorSession session(context,catalog);
    session.setRecentProjectsPath(root/"recent.json");
    const auto edit=[&](const std::string& op,Json args=nullptr,std::string merge={}) {
        if (args.is_null()) args=Json::object();
        auto r=session.edit(op,args,std::move(merge));
        if (!r) throw std::runtime_error(op+" "+r.diagnostics.dump());
        return r.value;
    };
    const auto fresh=Source::unusedFile(*context,{});
    check(fresh=="assets:/Graph.azurematerial" && Source::choices(*context).empty(),"Invalid choices before creation");
    const auto start=edit("mg.open",{{"asset",fresh},{"create",true}});
    check(Source::choices(*context)==std::vector<std::string>{fresh} &&
          Source::unusedFile(*context,{})=="assets:/Graph-2.azurematerial","Graph choice or collision handling");
    bool rejectedFolder=false;
    try { Source::unusedFile(*context,root); } catch (const std::exception&) { rejectedFolder=true; }
    check(rejectedFolder,"Suggested a graph outside project mounts");
    auto& doc=session.documentService<GraphDocument>();
    const auto arrange=[&](const Json& positions) {
        return session.edit("mg.arrange",{{"revision",doc.revision()},{"positions",positions}});
    };
    const Json points={{"1",{-35,12}},{"2",{302,16}}};
    check(arrange(points) && doc.positions()==points && !doc.pending(),"Move dirtied material source");
    check(!arrange({{"1",{2,3}},{"10",{8,9}}}) && !arrange({{"1",{1,2,3}}}) &&
          doc.positions()==points,"Invalid layout partially changed graph");
    edit("history.undo"); check(doc.positions().empty(),"Undo group move");
    edit("history.redo"); check(doc.positions()==points,"Redo group move");
    const auto file=doc.source().material;
    const auto asset=start.at("asset").get<std::string>();
    const auto slot=edit("material.slots",{{"node","block"}}).at("slots").at(0).at("id");
    edit("material.assign",{{"nodes",{"block"}},{"slotId",slot},{"material",asset}});
    edit("document.save");
    const auto before=context->undoCount();
    for (float x:{.2F,.3F}) edit("mg.patch",{{"node",1},{"fields",{{"color",{x,.5,.8}}}}},"color");
    session.edits().endContinuousEdit();
    // Scene counts exclude session history. A single undo must restore both patches.
    check(context->undoCount()==before && context->canUndo(),"Graph changed scene history");
    edit("history.undo");
    check(edit("mg.describe").at("graph")==start.at("graph"),"Undo color");
    edit("history.redo");
    edit("mg.save");
    check(MaterialData::load(file).parameters["baseColor"][0]==.3F,"Material color");
    edit("mg.output",{{"kind","StylizedToon"}});
    edit("mg.save");
    check(MaterialData::load(file).interpret([&](const auto& id){return context->assets().resolve(id);}).stylizedToon!=nullptr,
          "Constant StylizedToon");
    edit("history.undo");
    edit("mg.save");
    check(MaterialData::load(file).typeId=="azure.pbr","Undo output type");
    const auto add=[&](const std::string& kind,Json fields=nullptr) {
        Json args{{"kind",kind}};
        if (fields.is_object()) args["fields"]=fields;
        return edit("mg.add",args).at("graph").at("nodes").back().at("id").get<Id>();
    };
    const auto connect=[&](Id a,Id b,const std::string& pin) {
        return edit("mg.connect",{{"from",a},{"to",b},{"pin",pin}}).at("graph");
    };
    const auto scale=add("UVScale",{{"scale",{2,1}}});
    const auto scroll=add("UVScroll");
    const auto tex=add("Texture",{{"asset","assets:/tiles.png"}});
    const auto mix=add("Mix");
    const auto rim=add("Fresnel");
    const auto math=add("Math");
    const auto constant=add("Scalar",{{"value",.75}});
    connect(scale,scroll,"uv"); connect(scroll,tex,"uv");
    connect(tex,mix,"a"); connect(1,mix,"b"); connect(rim,mix,"t");
    connect(constant,math,"a"); connect(math,2,"roughness");
    const auto connected=connect(mix,2,"baseColor");
    const auto wireVersion=doc.revision();
    check(!session.edit("mg.disconnect-many",{{"edges",{0,99}},{"revision",wireVersion}}) &&
          doc.revision()==wireVersion,"Invalid batch partially disconnected");
    edit("mg.disconnect-many",{{"edges",{0,1}},{"revision",wireVersion}});
    check(doc.graph()->wires.size()+2==connected.at("links").size(),"Batch disconnect");
    edit("history.undo");
    check(edit("mg.describe").at("graph")==connected,"Atomic disconnect history");
    check(!session.edit("mg.disconnect-many",{{"edges",{0}},{"revision",wireVersion}}),"Stale wire ID");
    edit("mg.save");
    const auto dynamic=Graph::parse(connected);
    const auto program=Program::compile(dynamic);
    const auto slower=Program::compile(dynamic.changed("patch",{{"node",scroll},{"fields",{{"speed",{-.5,0}}}}}));
    const auto other=Program::compile(dynamic.changed("output",{{"kind","StylizedToon"}}));
    check(program.hook()==slower.hook() && program.fragment()!=slower.fragment() &&
        program.hook()==other.hook(),"Uniform edits or shading model invalidated a shared program");
    check(evaluate(program,imagePaths(*context,program)).atlas!=evaluate(slower,imagePaths(*context,slower)).atlas,
          "Parameter texture did not change with UV velocity");
    check(Program::compile(dynamic.changed("connect",{{"from",tex},{"to",2},{"pin","baseColor"}})).key!=program.key,
          "Connected program identity did not change");
    const auto material=MaterialData::load(file);
    check(material.typeId=="azure.pbr" && material.parameters["roughness"]==.375 && material.textures.size()==2,"PBR compile");
    const auto loaded=material.interpret([&](const auto& id){return context->assets().resolve(id);});
    check(loaded.baseColorWidth==tile && loaded.specularEmissiveHeight==height &&
        loaded.baseColorPixels[0]>220 && loaded.baseColorPixels[4*48+2]>220,"Texture scale and sampling");
    const auto accepted=files::read(file);
    const auto history=context->documentVersion();
    check(!session.edit("mg.connect",{{"from",scroll},{"to",scale},{"pin","uv"}}),"Accepted cycle");
    check(!session.edit("mg.connect",{{"from",tex},{"to",math},{"pin","a"}}),"Accepted invalid type");
    for (const auto* code:{"Cycle","TypeMismatch"})
        check(session.diagnostics().query({{"source","material-graph"},{"code",code}})["entries"].size()==1,"Missing diagnostic");
    check(history==context->documentVersion() && files::read(file)==accepted && edit("mg.describe")["graph"]==connected,
          "Invalid graph replaced last good output");
    const auto disconnected=edit("mg.disconnect",{{"to",2},{"pin","baseColor"}})["graph"];
    edit("history.undo"); check(edit("mg.describe")["graph"]==connected,"Undo disconnect");
    edit("history.redo"); check(edit("mg.describe")["graph"]==disconnected,"Redo disconnect");
    edit("history.undo");
    edit("mg.output",{{"kind","StylizedToon"}});
    const auto toon=edit("mg.save").at("graph");
    const auto stylized=MaterialData::load(file).interpret([&](const auto& id){return context->assets().resolve(id);});
    check(stylized.stylizedToon && stylized.matcapHeight==height,"Native StylizedToon");
    check(edit("mg.open",{{"asset",asset}})["graph"]==toon,"Lossless graph reload");
    check(files::read(doc.source().shader).find("pow(")!=std::string::npos,"Missing shader body");
    const auto source=doc.source();
    const auto materialBytes=files::read(file);
    const auto external=source.shaderBytes+"// external\n";
    files::replace(source.shader,external,source.shaderBytes);
    check(!session.edit("mg.save") && !session.edit("mg.open",{{"asset",asset}}),"Overwrote an external fragment");
    check(files::read(file)==materialBytes && files::read(source.graph)==source.graphBytes &&
        files::read(source.shader)==source.shaderBytes+"// external\n","External edit lost");
    files::replace(source.shader,source.shaderBytes,external);
    auto corrupt=Json::parse(source.graphBytes);
    corrupt["graph"]["nodes"][1]["fields"]["shadowBorder"]=.21;
    files::replace(source.graph,corrupt.dump(),source.graphBytes);
    check(!session.edit("mg.open",{{"asset",asset}}),"Accepted a stale graph source");
    files::replace(source.graph,source.graphBytes,corrupt.dump());
    check(edit("mg.open",{{"asset",asset}})["graph"]==toon,"Failed to restore a verified graph");
    const auto stack=edit("mg.cameras").at("order");
    check(stack.size()==3 && stack[0]["camera"]=="target" && stack[1]["camera"]=="camera" && stack[2]["camera"]=="top",
          "Resolved camera stack order");
    check(stack[1]["view"]["grade"]["exposureEv"]==1 && stack[2]["view"]["grade"]["exposureEv"]==0,"Volume layer mask");
    check(edit("mg.camera",{{"mode","stack"}})["mode"]=="stack","Stack mode");
    check(!session.edit("mg.camera",{{"mode","solo"},{"camera","other"}}),"Inactive base preview");
    edit("mg.camera",{{"mode","off"}});
    edit("node.select",{{"id","box"}});
    const auto box=*volumeAt(*context,"box");
    const auto lines=session.viewportOverlays().collect({*context,session.viewportView()},
        {{"post-process-volume","selected"}},{"box"});
    check(lines.size()==156 && lines.front().from[0]==1,"Box bounds or falloff");
    const auto saved=context->documentContent();
    const auto revision=context->revision();
    edit("mg.volume",{{"node","box"},{"revision",revision},{"halfExtents",{2,2,2}},{"blendDistance",1}});
    check(!session.edit("mg.volume",{{"node","box"},{"revision",revision},{"blendDistance",2}}),"Stale gesture");
    check(!session.edit("mg.volume",{{"node","box"},{"radius",0}}),"Incompatible shape");
    edit("history.undo"); check(context->documentContent()==saved,"Volume undo");
    edit("history.redo"); edit("document.save"); edit("document.reload");
    check(volumeAt(*context,"box")->halfExtents[0]==2,"Volume reload");
    auto sphere=box; sphere.shape=Volume::Shape::Sphere;
    check(bounds(sphere,"sphere").size()==192,"Sphere and falloff");
    const auto* editor=session.assetEditors().find("unknown","Graph.azmatgraph");
    check(editor && editor->createMenuLabel=="Shader Graph" && editor->panelId=="material-graph" &&
          session.plugins().panels().front()->title()=="Shader Graph" &&
          session.plugins().windowGroups().at("Rendering")==std::vector<std::string>{"material-graph"} &&
          session.assetEditors().find("material","Graph.azurematerial")->openOperation=="material.describe",
          "Shader Graph registration displaced the material inspector");
    fs::create_directory(root/"on"/"assets"/"Shaders");
    const auto checkBinding=[&](const std::string& sourceId) {
        const auto& database=session.context().assets();
        const auto& record=database.records().at(sourceId);
        const auto materialId=Json::parse(files::read(record.path)).at("asset").get<std::string>();
        auto sidecar=record.path;
        sidecar+=".azmeta";
        const auto metadata=Json::parse(files::read(sidecar));
        check(record.dependencies==std::vector<std::string>{materialId} &&
              metadata.at("dependencies")==record.dependencies && metadata.at("id")==sourceId &&
              database.resolve(materialId).extension()==".azurematerial",
              "New graph must publish the same material dependency on disk and in the editor");
    };
    const auto [id,path]=asset_creation::createRegistered(session,*editor,"assets:/Shaders");
    checkBinding(id);
    const auto [second,secondPath]=asset_creation::createRegistered(session,*editor,"assets:/Shaders");
    checkBinding(id);
    checkBinding(second);
    check(id!=second && path!=secondPath && fs::path(path).extension()==".azmatgraph","Graph name collision");
    const auto originalFile=files::read(session.context().assets().resolve(id));
    check(!session.edit(editor->createOperation,{{"destination",path}}) &&
          files::read(session.context().assets().resolve(id))==originalFile,"Create overwrote a graph");
    asset_editor::activate(session,*editor,{{"asset",id}});
    const auto opened=edit("mg.describe");
    check(session.workspace().consumePanelFocus("material-graph") && opened["sourceAsset"]==id &&
          opened["sourcePath"]==path && opened["graph"]==Graph::initial().encode() &&
          opened["asset"]!=id,"Source activation lost the generated material");
    const auto placed=edit("mg.add",{{"kind","Scalar"},{"position",{-125,47}},{"revision",opened["revision"]}});
    check(placed["positions"]["3"]==Json::array({-125,47}),"Lost graph-space position");
    edit("history.undo");
    check(edit("mg.describe")["graph"]==opened["graph"] && edit("mg.describe")["positions"].empty(),
          "Node creation and placement must undo together");
    edit("history.redo");
    const auto version=edit("mg.describe").at("revision");
    const auto erase=[&](Json nodes) {
        return session.edit("mg.remove-many",{{"nodes",nodes},{"revision",version}});
    };
    check(!erase({1,99}) && !erase({1,2}) && edit("mg.describe")["graph"]==placed["graph"],
          "Invalid selection deleted nodes or Surface");
    check(erase({1,3}) && edit("mg.describe")["positions"].empty() &&
          edit("mg.describe")["graph"]["links"].empty(),"Batch removal left wires or layout");
    edit("history.undo");
    check(!erase({1}),"Stale selection removed a restored node");
    const auto restored=edit("mg.save");
    check(restored["graph"]==placed["graph"] && restored["positions"]==placed["positions"],
          "Batch undo missed wires or positions");
    edit("mg.open",{{"asset",second}});
    check(edit("mg.open",{{"asset",path}})["graph"]==placed["graph"],"Source round trip");
    session.requestProject(EditorContext::openProject(project(root/"off",false)));
    session.pollTasks();
    check(!session.viewportOverlays().contains("post-process-volume") &&
        !session.viewportOverlays().contains("camera-stack") && !session.edits().registry().find("mg.open") &&
        !session.assetEditors().find("unknown",path) && session.plugins().panels().empty(),"Plugin unload");
}
}

int main() try {
    const auto root=fs::temp_directory_path()/("graph-"+newDocumentIdentity());
    check(fs::create_directory(root),"Cannot create test directory");
#ifdef _WIN32
    sharedGraphFile(root);
    busyGraphFile(root);
#endif
    exercise(root);
    fs::remove_all(root);
    std::cout<<"Material graph, bake, renderer binding, volumes, cameras and isolation passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
