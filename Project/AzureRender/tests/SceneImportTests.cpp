#include "assets/scene/SceneExchange.hpp"
#include "assets/geometry/SurfaceCoverage.hpp"
#include "editor/scene/SceneImportService.hpp"
#include "editor/EditorSession.hpp"
#include "editor/commands/EditTransaction.hpp"
#include "runtime/GameRuntime.hpp"
#include "runtime/PhysicsWorld.hpp"
#include "runtime/physics/PhysicsShapeFactory.hpp"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <thread>
using namespace azurerender;
using Json=nlohmann::json;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
void write(const std::filesystem::path& path,const Json& value){std::ofstream(path)<<value.dump(2);}
Json run(EditorSession& session,const std::string& command,Json args=Json::object()){auto result=session.edit(command,args);if(!result)throw std::runtime_error(command+": "+result.diagnostics.dump());return result.value;}
Json fixture(){return {{"schemaVersion",1},{"id","shared-room"},{"unitMeters",.01},{"upAxis","Y"},{"resources",Json::array({{{"id","panel"},{"path","panel.gltf"}}})},{"nodes",Json::array({{{"id","root"},{"localTransform",{{"translation",{100,0,0}}}}},{{"id","left"},{"parent","root"},{"meshRef","panel"},{"localTransform",{{"translation",{0,200,0}},{"scale",{-1,2,1}}}}},{{"id","right"},{"parent","root"},{"meshRef","panel"}}})}};}
// Verify each probe independently so a surface miss cannot hide an obstructed passage.
bool checkGeometry(const EditorContext& context,const std::string& id,const Json& queries) {
    bool passed=true;
    RuntimeLifecycle runtime;
    auto scene=context.scene();
    SceneNode actor;
    actor.id="acceptance-capsule";
    actor.visible=false;
    scene.nodes.push_back(actor);
    runtime.loadScene(scene);
    for (const auto& [node,components]:context.runtimeComponents())
        installComponents(runtime.world(),runtime.entity(node),components);
    runtime.start();
    GameRuntime game(runtime);
    auto& physics=game.physics();
    physics.setMeshResolver(collisionMeshAssets(context.assets()));
    physics.step(runtime,1.F/60,{});
    for (const auto& probe:queries.at("rays")) {
        const auto hit=physics.raycast(probe.at("origin"),probe.at("delta"));
        const auto& expected=probe.at("fraction");
        const bool ok=expected.is_null() ? !hit : hit && hit->entity==runtime.entity(id)
            && std::abs(hit->fraction-expected.get<float>())<.002F;
        std::cout<<"ray "<<(hit ? std::to_string(hit->fraction) : "clear")<<" passed="<<ok<<'\n';
        passed &= ok;
    }
    for (const auto& probe:queries.at("sweeps")) {
        const auto hit=physics.sphereSweep(probe.at("origin"),probe.at("delta"),probe.at("radius"),
                                           ecs::kInvalidEntity,SweepTriangleFaces::Both);
        const bool ok=probe.at("hit").get<bool>() ? hit && hit->entity==runtime.entity(id) : !hit;
        std::cout<<"sphere "<<(hit ? std::to_string(hit->fraction) : "clear")<<" passed="<<ok<<'\n';
        passed &= ok;
    }
    auto hero=runtime.entity(actor.id);
    if (queries.contains("project")) {
        const auto cameraId=queries.at("camera").get<std::string>();
        const auto selection=resolveGameCamera(runtime,scene);
        const bool active=selection.view.has_value() && selection.node==cameraId;
        std::cout<<"selected authored camera="<<selection.node<<" passed="<<active<<'\n';
        passed &= active;
        const auto follow=runtime.world().tryGet<game::ThirdPersonCamera>(runtime.entity(cameraId));
        if (follow) {
            hero=runtime.entity(follow->target);
            require(runtime.world().tryGet<game::Character>(hero)!=nullptr,"Follow camera must reference the authored character");
            const auto& sweep=queries.at("sweeps").front();
            auto anchor=sweep.at("origin").get<std::array<float,3>>();
            anchor[1]-=follow->targetHeight;
            game.activateCamera(*follow,anchor);
            game.camera().orbit(-90.F/follow->sensitivity,-15.F/follow->sensitivity,*follow);
            game.updateCamera(anchor,1.F/60,hero);
            const bool contracted=game.camera().actualDistance()<follow->distance-.1F;
            std::cout<<"follow boom="<<game.camera().actualDistance()<<" requested="<<follow->distance<<" passed="<<contracted<<'\n';
            passed &= contracted;
        }
    }
    if (hero==runtime.entity(actor.id)) runtime.world().addComponent(hero,game::Character{});
    for (const auto& motion:queries.at("motions")) {
        // Each route gets fresh velocity, contact state, and Jolt bodies.
        PhysicsWorld route;
        route.setMeshResolver(collisionMeshAssets(context.assets()));
        const auto start=motion.at("start").get<std::array<float,3>>();
        auto& position=runtime.world().tryGet<ecs::TransformComponent>(hero)->translation;
        position=start;
        position[1]-=runtime.world().tryGet<game::Character>(hero)->centerOffset;
        const auto velocity=motion.at("velocity").get<std::array<float,2>>();
        for (int i=0;i<motion.at("frames").get<int>();++i)
            route.step(runtime,1.F/60,{{hero,{velocity[0],velocity[1],false,true}}});
        const float dx=position[0]-start[0], dz=position[2]-start[2];
        const bool ok=dx>=motion.value("minDx",-0.1F) && dx<=motion.value("maxDx",0.1F) &&
                      dz>=motion.value("minDz",-0.1F) && dz<=motion.value("maxDz",0.1F);
        std::cout<<"character dx="<<dx<<" dz="<<dz<<" passed="<<ok<<'\n';
        passed &= ok;
    }
    return passed;
}

void checkBinding(const EditorContext& ctx,const std::string& target,const Json& queries) {
    const auto doc=ctx.levelDocument();
    const auto& nodes=doc.at("nodes");
    const auto draw=std::find_if(nodes.begin(),nodes.end(),[&](const Json& n){return n.at("id")==target;});
    require(draw!=nodes.end(),"Original draw must own the binding");
    const auto res=std::find_if(doc.at("resources").begin(),doc.at("resources").end(),
        [&](const Json& r){return r.at("id")==draw->at("resourceId");});
    require(res!=doc.at("resources").end() && res->at("asset")==queries.at("visual"),"Visual model identity changed");
    require(draw->at("components").at("azure.rigid-body").at("data").at("mesh")==queries.at("mesh"),
            "Collision model identity changed");
    std::size_t matchingBodies=0;
    for (const auto& n:nodes) {
        const auto& parts=n.at("components");
        if (parts.contains("azure.rigid-body") && parts.at("azure.rigid-body").at("data").value("mesh","")==queries.at("mesh"))
            ++matchingBodies;
    }
    require(matchingBodies==1,"Expected a single collider for the selected source asset");
}

void checkClippedCorner(){
    const SurfaceMesh source{"panel","visual",{{{{0,0,0},{4,0,0},{0,0,4}}}}};
    constexpr double cut=2e-6;
    const SurfaceMesh cover{"trim","installed",{{{{-1,0,-1},{1+cut,0,-1},{-1,0,1+cut}}}}};
    ResidualBatch output;
    const auto row=measureSurfaceCoverage({source},{cover},.001,10000,false,&output).at("members").at(0);
    double accepted=0;
    for(const auto& piece:output.at(0)){
        const auto& t=piece.world;
        for(const auto& v:t)require(v[0]+v[2]>=cut-1e-8,"Stable residual crosses the clipped corner");
        const double twice=(t[1][0]-t[0][0])*(t[2][2]-t[0][2])-(t[2][0]-t[0][0])*(t[1][2]-t[0][2]);
        require(twice>=2e-5,"Stable residual contains a tiny triangle");
        accepted+=twice*.5;
    }
    require(std::abs(accepted-row.at("nearResidualM2").get<double>())<=8e-6,
            "Stable residual beside a clipped corner was discarded");
    const auto deferred=row.at("deferredWorldSliverM2").get<double>();
    require(deferred>0 && std::abs(accepted+deferred-row.at("nearResidualM2").get<double>())<1e-7,
            "Clipped corner must account for the unbound sliver");
}

void checkResidualSeam(){
    const SurfaceMesh floor{"floor","entire",{
        {{{-3,0,-2},{-3,0,2},{3,0,2}}},{{{-3,0,-2},{3,0,2},{3,0,-2}}}}};
    const SurfaceMesh left{"left","installed",{
        {{{-3,0,-2},{-3,0,2},{0,0,2}}},{{{-3,0,-2},{0,0,2},{0,0,-2}}}}};
    ResidualBatch batch;
    auto report=measureSurfaceCoverage({floor},{left,left},.001,100000,true,&batch);
    CollisionMesh installed,added;
    auto append=[](CollisionMesh& out,const SurfaceTriangle& tri){
        CollisionTriangle value{};
        for(int j=0;j<3;++j)for(int k=0;k<3;++k)value[j][k]=static_cast<float>(tri[j][k]);
        out.push_back(value);
    };
    for(const auto& tri:left.faces)append(installed,tri);
    double area=0;
    for(const auto& face:batch.at(0)){
        const auto& t=face.world;
        for(const auto& p:t)require(p[0]>=-1e-7,"Restored floor overlaps occupied half");
        area+=.5*((t[1][2]-t[0][2])*(t[2][0]-t[0][0])-(t[2][2]-t[0][2])*(t[1][0]-t[0][0]));
        append(added,t);
    }
    require(std::abs(area-12)<1e-6 && std::abs(report["members"][0]["nearCoveredM2"].get<double>()-12)<1e-6,
            "Duplicate references must leave exactly the other half of the floor");
    RuntimeLifecycle runtime;
    SceneDocument scene;
    for(const auto* name:{"left","right","hero"}){SceneNode n;n.id=name;scene.nodes.push_back(n);}
    scene.nodes.back().translation={-1,1,0};
    runtime.loadScene(scene);
    for(const auto* id:{"left","right"}){
        game::RigidBody b;b.shape="mesh";b.mesh=id;runtime.world().addComponent(runtime.entity(id),b);
    }
    const auto hero=runtime.entity("hero");
    runtime.world().addComponent(hero,game::Character{});runtime.start();
    PhysicsWorld physics;
    physics.setMeshResolver([&](const std::string& s){return s=="left"?installed:added;});
    for(int i=0;i<25;++i)physics.step(runtime,1.F/60,{});
    for(float x:{-.01F,0.F,.01F}){
        auto hit=physics.sphereSweep({x,.5F,1.F},{0,-1,0},.12F,hero,SweepTriangleFaces::Both);
        require(hit && std::abs(hit->fraction-.38F)<.002F,"Sphere lost contact at a generated seam");
    }
    const auto& pos=runtime.world().tryGet<ecs::TransformComponent>(hero)->translation;
    const auto y=pos[1];
    for(int i=0;i<60;++i){
        physics.step(runtime,1.F/60,{{hero,{2,0,false,true}}});
        require(physics.grounded(hero) && std::abs(pos[1]-y)<.005F,"Capsule lost support at a generated seam");
    }
    require(pos[0]>.95F,"Capsule snagged at a generated seam");
    std::cout<<"residual seam area="<<area<<" grounded=60 sphere=3 endX="<<pos[0]<<'\n';
}
Json sampleSurfaces(const EditorContext& context,const Json& preview){
    RuntimeLifecycle runtime;runtime.loadScene(context.scene());
    for(const auto& [node,c]:context.runtimeComponents())installComponents(runtime.world(),runtime.entity(node),c);
    runtime.start();
    PhysicsWorld physics;physics.setMeshResolver(collisionMeshAssets(context.assets()));physics.step(runtime,1.F/60,{});
    Json probes=Json::object();
    for(const auto& row:preview.at("members")){
        if(!row.contains("witness") || row.at("witness").is_null())continue;
        const auto id=row.at("node").get<std::string>();
        const auto t=row.at("witness").get<SurfaceTriangle>();
        std::array<float,3> n{},center{};
        for(int i=0;i<3;++i){
            const auto j=(i+1)%3,k=(i+2)%3;
            n[i]=static_cast<float>((t[1][j]-t[0][j])*(t[2][k]-t[0][k])-(t[1][k]-t[0][k])*(t[2][j]-t[0][j]));
            center[i]=static_cast<float>((t[0][i]+t[1][i]+t[2][i])/3);
        }
        const float length=std::sqrt(n[0]*n[0]+n[1]*n[1]+n[2]*n[2]);
        require(length>0,"Degenerate surface witness");
        if(row.contains("clearCenter")){
            const auto point=row.at("clearCenter").get<std::array<float,3>>();
            std::array<float,3> clearDelta{};
            for(int i=0;i<3;++i)clearDelta[i]=.12F*n[i]/length;
            const auto ray=physics.raycast(point,clearDelta);
            const auto sphere=physics.sphereSweep(point,clearDelta,.01F,ecs::kInvalidEntity,SweepTriangleFaces::Both);
            require(!ray && !sphere,"Expected a clear ray and sphere beside the structural mesh");
        }
        for(float sign:{1.F,-1.F}){
            std::array<float,3> start{},delta{};
            for(int i=0;i<3;++i){delta[i]=sign*.12F*n[i]/length;start[i]=center[i]-.5F*delta[i];}
            const auto ray=physics.raycast(start,delta);
            const auto sphere=physics.sphereSweep(start,delta,.01F,ecs::kInvalidEntity,SweepTriangleFaces::Both);
            probes[id].push_back({{"origin",start},{"delta",delta},{"clear",!ray&&!sphere},
                {"ray",ray?Json(ray->fraction):Json(nullptr)},{"sphere",sphere?Json(sphere->fraction):Json(nullptr)},
                {"matched",ray && sphere && ray->entity==runtime.entity(id) && sphere->entity==runtime.entity(id)
                    && std::abs(ray->fraction-.5F)<.002F && std::abs(sphere->fraction-5.F/12)<.002F}});
        }
    }
    return probes;
}
void checkResidualProject(const std::filesystem::path& config){
    Json q;std::ifstream(config)>>q;
    const auto root=config.parent_path(),project=root/q.at("project").get<std::string>(),level=root/q.at("level").get<std::string>();
    auto context=EditorContext::openProject(project,level);
    const auto old=context->levelDocument();
    Json args=q.at("args"),preview,applied,initial;
    args["path"]=(root/q.at("source").get<std::string>()).u8string();
    {
        EditorSession session(context);
        preview=run(session,"scene.collision-residual-preview",args);write(root/"preview.json",preview);
        require(old==context->levelDocument() && preview.at("members").size()==args.at("nodes").size(),"Incomplete or mutating preview");
        require(preview.at("reserved")==q.at("reserved"),"Authored passage selection changed");
        if(q.at("reserved")==0){
            require(preview.at("changes").get<int>()>0,"No geometry recovered");
            initial=sampleSurfaces(*context,preview);write(root/"initial.json",initial);
        }
        args["confirmation"]=preview.at("confirmation");
        applied=run(session,"scene.collision-residual-apply",args);write(root/"applied.json",applied);
        require(applied.at("members")==preview.at("members"),"Stale preview published");
        if(q.at("reserved")!=0){
            require(applied.at("changes")==0 && old==context->levelDocument(),"Reserved route was modified");
            for(const auto& probe:q.at("probes"))require(checkGeometry(*context,probe.at("node"),probe),"Reserved passage failed");
            return;
        }
        auto expected=old;
        const auto now=context->levelDocument();
        for(auto& node:expected.at("nodes")){
            const auto id=node.at("id").get<std::string>();
            if(applied.at("bindings").contains(id))node["components"]["azure.rigid-body"]["data"]["mesh"]=applied.at("bindings").at(id);
        }
        const auto pkg=q.at("package").get<std::string>();
        expected["sceneImports"][pkg]["collisionOverrides"]=now.at("sceneImports").at(pkg).at("collisionOverrides");
        require(expected==now,"Residual edit modified unrelated state");
        run(session,"document.save");
    }
    context.reset();
    context=EditorContext::openProject(project,level);
    EditorSession reopened(context);
    args.erase("confirmation");
    const auto saved=context->levelDocument();
    auto repeat=run(reopened,"scene.collision-residual-preview",args);write(root/"repeat.json",repeat);
    require(repeat.at("changes")==0,"Residual update is not idempotent");
    args["confirmation"]=repeat.at("confirmation");
    require(run(reopened,"scene.collision-residual-apply",args).at("changes")==0 && context->levelDocument()==saved,"Unexpected repeat edits");
    auto coverage=run(reopened,"scene.collision-coverage",q.at("coverage"));write(root/"final-coverage.json",coverage);
    const auto final=sampleSurfaces(*context,preview);write(root/"final.json",final);
    int restored=0;
    for(const auto& [id,values]:final.items()){
        for(size_t i=0;i<values.size();++i)if(initial.at(id)[i].at("clear") && values[i].at("matched")){++restored;break;}
    }
    std::cout<<"restored physical witnesses="<<restored<<'\n';
    require(restored>0,"No independently empty segment gained a blocking surface");
    for(const auto& probe:q.at("probes"))require(checkGeometry(*context,probe.at("node"),probe),"Passage regression");
}
void checkSurfaceUnion() {
    const SurfaceTriangle whole{{{0,0,0},{2,0,0},{0,2,0}}};
    const SurfaceTriangle quarter{{{0,0,0},{1,0,0},{0,1,0}}};
    auto reversed=quarter;std::swap(reversed[0],reversed[1]);
    SurfaceMesh candidate{"candidate","model",{whole}};
    std::vector<SurfaceMesh> refs={{"a","quarter",{quarter}},{"b","reverse",{reversed}}};
    auto row=measureSurfaceCoverage({candidate},refs,.001,10000,false).at("members").at(0);
    require(std::abs(row.at("areaM2").get<double>()-2.)<1e-8 &&
            std::abs(row.at("nearCoveredM2").get<double>()-.5)<1e-8 &&
            row.at("contributors").size()==2,"Overlapping reference areas must be unioned once");
    auto shifted=whole;for(auto& p:shifted)p[2]+=.0005;
    row=measureSurfaceCoverage({candidate},{{"offset","model",{shifted}}},.001,10000,false).at("members").at(0);
    require(row.at("strictCoveredM2")==0 && std::abs(row.at("nearCoveredM2").get<double>()-2.)<1e-8,
            "Near-plane tolerance sensitivity must be reported separately");
    row=measureSurfaceCoverage({candidate},{{"candidate","proxy",{quarter}}},.001,10000,true).at("members").at(0);
    require(std::abs(row.at("nearCoveredM2").get<double>()-.5)<1e-8,"An installed proxy on the same node counts, its peer visual does not");
    const SurfaceTriangle adjacent{{{0,0,0},{2,0,0},{0,-2,0}}};
    row=measureSurfaceCoverage({candidate},{{"touch","model",{adjacent}}},.001,10000,false).at("members").at(0);
    require(row.at("nearCoveredM2")==0 && row.at("untouchedFaces")==Json::array({0}),"Edge contact adds no coverage");
    bool exhausted=false;
    try {measureSurfaceCoverage({candidate},refs,.001,1,false);} catch(const std::invalid_argument&){exhausted=true;}
    require(exhausted,"Incomplete work must reject within the budget");
}
void checkOriginalCollision(const std::filesystem::path& root, const std::filesystem::path& fixture,
                            bool exportPlayer=false) {
    Json config;
    std::ifstream(fixture)>>config;
    Project::create(root,config.at("exchange").at("id").get<std::string>());
    const auto assets=root/"assets";
    for(const auto& model:config.at("models")) {
        const auto name=model.get<std::string>();
        std::filesystem::copy_file(fixture.parent_path()/name,assets/name);
    }
    const auto source=assets/"structure.azuresceneexchange";
    const auto project=root/"project.azureproject";
    const auto level=assets/"structure.azurelevel";
    Json document={{"schemaVersion",1},{"id","structure"},{"sceneType","sample"},
                   {"resources",Json::array()},{"nodes",Json::array()}};
    if(exportPlayer) {
        Json descriptor;
        std::ifstream(project)>>descriptor;
        descriptor["startupScene"]="assets:/structure.azurelevel";
        write(project,descriptor);
        document["sceneType"]="character";
        document["renderSettings"]={{"platform",false}};
        const auto component=[](const char* type,int version,Json data) {
            return Json{{"type",type},{"version",version},{"data",std::move(data)}};
        };
        document["nodes"]={
            {{"id","hero"},{"components",{
                {"azure.transform",component("azure.transform",1,{{"translation",config.at("playerSpawn")}})},
                {"azure.character",component("azure.character",4,{{"speed",2},{"centerOffset",.9}})}}}},
            {{"id","follow"},{"components",{
                {"azure.third-person-camera",component("azure.third-person-camera",1,
                    {{"target","hero"},{"distance",3},{"targetHeight",1.1},{"shoulder",0}})}}}}
        };
    }
    write(level,document);
    const auto exchange=config.at("exchange");
    auto visual=exchange;
    visual.erase("collisionImport");
    for(auto& node:visual.at("nodes")) node.erase("components");
    write(source,visual);

    Json ids;
    const Json args={{"path",source.u8string()}};
    {
        auto context=EditorContext::openProject(project,level);
        EditorSession session(context);
        ids=run(session,"scene.import",args).at("nodeMap");
        const auto before=context->levelDocument();
        write(source,exchange);
        const auto preview=run(session,"scene.collision-preview",args);
        require(context->levelDocument()==before,"Original fixture preview changed the level");
        require(preview.at("changes")==config.at("bodies"),"Unexpected original fixture bindings");
        const auto applied=run(session,"scene.collision-apply",args);
        require(applied.at("members")==preview.at("members") && applied.at("meshBodies")==config.at("bodies"),
                "Original fixture bindings diverged from preview");
        run(session,"document.save");
    }
    auto reopened=EditorContext::openProject(project,level);
    EditorSession session(reopened);
    const auto before=reopened->levelDocument();
    require(run(session,"scene.collision-apply",args).at("changes")==0,"Original fixture rebound on reopen");
    for(const auto& probe:config.at("probes")) {
        const auto id=ids.at(probe.at("node").get<std::string>());
        std::cout<<"original fixture surface "<<probe.at("node").get<std::string>()<<'\n';
        const auto result=run(session,"scene.collision-coverage",{{"nodes",{id}},{"references",{id}}});
        const auto& row=result.at("members").at(0);
        const auto covered=row.at("nearCoveredM2").get<double>();
        const auto area=row.at("areaM2").get<double>();
        const auto minimum=probe.value("minCoverage",1.0), maximum=probe.value("maxCoverage",1.0);
        std::cout<<"coverage "<<covered<<'/'<<area<<" m2\n";
        require(area>0 && covered/area>=minimum-1e-6 && covered/area<=maximum+1e-6,"Unexpected coverage for original fixture");
        if(!exportPlayer) require(checkGeometry(*reopened,id,probe),"Original fixture geometry or passage failed");
    }
    require(reopened->levelDocument()==before,"Original fixture readback changed the level");
    std::cout<<"original fixture bodies="<<config.at("bodies")<<" repeat changes=0\n";
}
void checkCoverageProject(const std::filesystem::path& config) {
    Json q; std::ifstream(config)>>q;
    const auto root=config.parent_path();
    auto context=EditorContext::openProject(root/q.at("project").get<std::string>(),root/q.at("level").get<std::string>());
    EditorSession session(context);
    const auto before=context->documentContent();
    for (const auto& task:q.at("checks")) {
        auto result=run(session,"scene.collision-coverage",task.at("args"));
        write(root/task.at("output").get<std::string>(),result);
        require(result.at("members").size()==task.at("args").at("nodes").size(),"Incomplete coverage report");
    }
    for (const auto& probe:q.value("probes",Json::array()))
        require(checkGeometry(*context,probe.at("node").get<std::string>(),probe),"Frozen physical probe failed");
    require(before==context->documentContent(),"Coverage review changed the project");
}
// Exercise the normal batch service with multiple independent source packages on one level.
void checkPairedCollision(const std::filesystem::path& config) {
    Json q;std::ifstream(config)>>q;
    const auto root=config.parent_path(),project=root/q.at("project").get<std::string>(),level=root/q.at("level").get<std::string>();
    auto context=EditorContext::openProject(project,level);
    auto batch=[&](EditorSession& session){
        auto& edits=session.edits();
        const auto version=edits.version();
        std::vector<EditRequest> requests;
        for(const auto& item:q.at("packages")){
            const auto path=root/item.at("source").get<std::string>();
            requests.push_back({item.at("package").get<std::string>(),"scene.collision-apply",{{"path",path.u8string()}},version,{}});
        }
        const auto result=edits.executeBatch(requests);
        if(!result)throw std::runtime_error("Collision package transaction: "+result.diagnostics.dump());
        return result.value;
    };
    const auto before=context->levelDocument();
    auto expected=before;
    const auto initial=sampleSurfaces(*context,q);write(root/"initial.json",initial);
    {
        EditorSession session(context);
        Json previews=Json::array();
        for(const auto& item:q.at("packages")){
            const auto path=root/item.at("source").get<std::string>();
            const auto preview=run(session,"scene.collision-preview",{{"path",path.u8string()}});
            require(preview.at("members").size()==item.at("members") && preview.at("changes")==item.at("changes"),
                "Incomplete source selection");
            require(preview.at("summary").at("deletedOrUnmapped").at("instances")==item.at("missing"),"Local deletions lost");
            previews.push_back(preview);
        }
        require(context->levelDocument()==before,"Preview mutated level");
        write(root/"preview.json",previews);
        const auto applied=batch(session);write(root/"applied.json",applied);
        const auto after=context->levelDocument();
        auto findNode=[](auto& doc,const std::string& id)->auto&{
            auto& nodes=doc.at("nodes");
            const auto it=std::find_if(nodes.begin(),nodes.end(),[&](const Json& n){return n.at("id")==id;});
            if(it==nodes.end())throw std::runtime_error("Local deletion recreated");
            return *it;
        };
        for(size_t i=0;i<applied.size();++i){
            const auto& item=q.at("packages").at(i);
            const auto key=item.at("package").get<std::string>();
            require(applied[i].at("members")==previews[i].at("members"),"Preview differs from committed source selection");
            for(const auto& row:applied[i].at("members")){
                if(row.at("status")!="bind")continue;
                const auto id=row.at("node").get<std::string>();
                const auto& body=findNode(after,id).at("components").at("azure.rigid-body");
                require(body.at("data").at("mesh")==item.at("bindings").at(id),"Unexpected model or proxy");
                findNode(expected,id)["components"]["azure.rigid-body"]=body;
                expected["sceneImports"][key]["baseline"][id]["components"]["azure.rigid-body"]=body;
            }
        }
        require(expected==after,"An unselected node, proxy or local edit changed");
        run(session,"document.save");
    }
    context.reset();
    context=EditorContext::openProject(project,level);EditorSession reopened(context);
    const auto saved=context->levelDocument();
    require(expected==saved,"Saved package state changed on reopen");
    const auto repeat=batch(reopened);write(root/"repeat.json",repeat);
    for(const auto& item:repeat)require(item.at("changes")==0,"Repeated package edit recreated a binding");
    require(context->levelDocument()==saved,"Repeated edit changed the saved level");
    const auto final=sampleSurfaces(*context,q);write(root/"final.json",final);
    for(const auto& probe:q.at("members")){
        const auto id=probe.at("node").get<std::string>();
        bool restored=false;
        for(size_t i=0;i<2;++i)restored|=initial.at(id)[i].at("clear") && final.at(id)[i].at("matched");
        require(restored,"Expected an empty segment to gain a mesh ray and sphere hit");
    }
    std::cout<<"verified restored surfaces and neighbouring clear segments="<<q.at("members").size()<<'\n';
    for(const auto& probe:q.at("probes"))require(checkGeometry(*context,probe.at("node"),probe),"Central passage regression");
}
void checkCollisionBatch(const std::filesystem::path& config) {
    Json q; std::ifstream(config)>>q;
    const auto root=config.parent_path();
    const auto project=root/q.at("project").get<std::string>();
    const auto level=root/q.at("level").get<std::string>();
    auto context=EditorContext::openProject(project,level);
    auto args=q.at("selection");
    args["path"]=(root/q.at("source").get<std::string>()).u8string();
    const auto before=context->levelDocument();
    Json result;
    {
        EditorSession session(context);
        const auto preview=run(session,"scene.collision-preview",args);
        require(context->levelDocument()==before,"Preview mutated the level");
        write(root/"preview.json",preview);
        require(preview.at("members").size()==q.at("members").get<std::size_t>(),"Incomplete batch");
        require(preview.at("changes").get<unsigned>()>0,"Expected qualified bindings");
        result=run(session,"scene.collision-apply",args);
        require(result.at("members")==preview.at("members"),"Applied selection differs from preview");
        auto expected=before;
        const auto after=context->levelDocument();
        for (const auto& row:result.at("members")) {
            if (row.at("status")!="bind") continue;
            auto nodeId=row.at("node").get<std::string>();
            auto findNode=[&](auto& levelDoc)->auto& {
                return *std::find_if(levelDoc.at("nodes").begin(),levelDoc.at("nodes").end(),[&](const Json& n){return n.at("id")==nodeId;});};
            const auto body=findNode(after).at("components").at("azure.rigid-body");
            const auto expectedMesh=q.value("expectedMeshes",Json::object()).value(nodeId,row.at("model").get<std::string>());
            require(body.at("data").at("mesh")==expectedMesh,"Collision body differs from its expected model");
            findNode(expected)["components"]["azure.rigid-body"]=body;
            expected["sceneImports"][q.at("package").get<std::string>()]["baseline"][nodeId]["components"]["azure.rigid-body"]=body;
        }
        require(expected==after,"Batch changed unrelated local state");
        run(session,"document.save");
    }
    context.reset();
    context=EditorContext::openProject(project,level);
    EditorSession reopened(context);
    const auto saved=context->levelDocument();
    require(run(reopened,"scene.collision-apply",args).at("changes")==0 && context->levelDocument()==saved,"Reopened batch is not idempotent");
    write(root/"result.json",result);
    for (const auto& probe:q.at("probes")) {
        const auto id=probe.at("node").get<std::string>();
        require(checkGeometry(*context,id,probe),"Representative geometry check failed");
    }
}
void importSource(EditorSession& session,const std::string& path,bool asynchronous) {
    if (asynchronous) {
        run(session,"scene.import-start",{{"path",path}});
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(120);
        while (std::chrono::steady_clock::now()<deadline) {
            session.pollTasks();
            if (session.tasks().report().back().at("state")!="running") break;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        require(session.tasks().report().back().at("state")=="completed","Async mesh import failed");
    } else {
        run(session,"scene.import",{{"path",path}});
    }
}

void checkImportedCollision(const std::filesystem::path& root, bool asynchronous) {
    const auto project=root/"project.azureproject";
    auto context=EditorContext::openProject(project);
    EditorSession session(context);
    const auto path=(root/"assets/structure.azuresceneexchange").u8string();
    Json queries;
    std::ifstream(root/"queries.json") >> queries;
    importSource(session,path,asynchronous);
    const auto before=session.context().documentContent();
    run(session,"scene.import",{{"path",path}});
    require(context->documentContent()==before,"Reimport must preserve collision bindings");
    run(session,"document.save");
    const auto reopened=EditorContext::openProject(project);
    const auto imported=reopened->levelDocument().at("sceneImports");
    require(imported.size()==1,"Expected one saved import");
    const auto& record=imported.begin().value();
    require(record.at("collisionImport").at("mode")=="staticMesh","Saved import must record collision policy");
    const auto id=record.at("nodeMap").at(queries.at("sourceNode").get<std::string>()).get<std::string>();
    checkBinding(*reopened,id,queries);
    std::cout<<"reimported hierarchy\n";
    const bool importPassed=checkGeometry(*reopened,id,queries);
    const auto level=root/"assets/authored.azurelevel";
    auto authored=EditorContext::openProject(project,level);
    EditorSession authorSession(authored);
    run(authorSession,"document.save");
    authored=EditorContext::openProject(project,level);
    const auto target=queries.at("sourceNode").get<std::string>();
    checkBinding(*authored,target,queries);
    require(authored->scene().nodes.size()==queries.at("nodeCount").get<std::size_t>(),"Authored hierarchy gained nodes");
    const auto camera=queries.at("camera").get<std::string>();
    require(authored->runtimeComponents().at(camera).at("azure.camera").at("data").at("enabled")==queries.at("cameraEnabled"),
            "Authored camera state changed");
    std::cout<<"saved production hierarchy camera="<<camera<<'\n';
    const bool levelPassed=checkGeometry(*authored,target,queries);
    require(importPassed && levelPassed,"Imported or authored hierarchy failed geometry checks");
}

// Exercise the complete exchange package in a new level on the real mounts, and
// the separately authored gameplay level with all local edits and physics bodies.
enum class ProjectCheck { SyncImport, AsyncImport, SavedLevel };

void checkProjectCollision(const std::filesystem::path& root, ProjectCheck mode) {
    Json q;
    std::ifstream(root/"full.json")>>q;
    const auto dir=root.parent_path()/"production"/root.filename();
    const auto project=dir/q.at("project").get<std::string>();
    const auto source=(dir/q.at("source").get<std::string>()).u8string();
    using Clock=std::chrono::steady_clock;
    const auto report=[](const char* step,Clock::time_point start,const EditorContext& context) {
        const auto& stats=context.assets().refreshStatistics();
        std::cout<<step<<" seconds="<<std::chrono::duration<double>(Clock::now()-start).count()
                 <<" indexReadBytes="<<stats.sourceBytesRead<<" indexReadFiles="<<stats.filesRead
                 <<" indexReusedFiles="<<stats.filesReused<<'\n';
    };
    const bool readback=mode==ProjectCheck::SavedLevel;
    bool imported=false;
    try {
        const auto scratch=dir/q.at("scratch").get<std::string>();
        const auto start=Clock::now();
        auto context=EditorContext::openProject(project,scratch);
        if (!readback) {
            EditorSession session(context);
            importSource(session,source,mode==ProjectCheck::AsyncImport);
            const auto before=context->documentContent();
            run(session,"scene.import",{{"path",source}});
            require(context->documentContent()==before,"Full exchange reimport changed its bindings");
            run(session,"document.save");
            context=EditorContext::openProject(project,scratch);
        }
        report("Imported document open",start,*context);
        const auto imports=context->levelDocument().at("sceneImports");
        const auto target=imports.begin().value().at("nodeMap").at(q.at("sourceKey").get<std::string>()).get<std::string>();
        if (readback) {
            require(context->scene().nodes.size()==q.at("importedNodes").get<std::size_t>() &&
                    context->scene().resources.size()==q.at("importedResources").get<std::size_t>() &&
                    target==q.at("importedNode").get<std::string>(),"Frozen import mapping changed on reopen");
        }
        checkBinding(*context,target,q);
        std::cout<<"complete exchange reopened: "<<context->scene().nodes.size()<<" nodes\n";
        imported=true;
    } catch (const std::exception& e) {std::cerr<<"complete exchange: "<<e.what()<<'\n';}
    const auto level=dir/q.at("level").get<std::string>();
    auto start=Clock::now();
    auto context=EditorContext::openProject(project,level);
    report("Gameplay document open",start,*context);
    const auto target=q.at("sourceNode").get<std::string>();
    checkBinding(*context,target,q);
    EditorSession session(context);
    // The gameplay document retains intentional local changes to the imported hierarchy.
    bool preserved=true;
    if (!readback) {
        const auto before=context->documentContent();
        const auto conflict=session.edit("scene.import",{{"path",source}});
        preserved=!conflict && conflict.diagnostics.dump().find("Scene reimport conflict")!=std::string::npos
            && context->documentContent()==before;
        std::cout<<"local edits preserved="<<preserved<<'\n';
    }
    start=Clock::now();
    run(session,"document.save");
    report("Gameplay document save",start,*context);
    start=Clock::now();
    context=EditorContext::openProject(project,level);
    report("Gameplay document reopen",start,*context);
    require(context->scene().nodes.size()==q.at("nodeCount").get<std::size_t>() &&
            context->scene().resources.size()==q.at("resources").get<std::size_t>(),"Gameplay level hierarchy changed");
    checkBinding(*context,target,q);
    std::cout<<"gameplay level reopened: "<<context->scene().nodes.size()<<" nodes\n";
    start=Clock::now();
    const bool geometry=checkGeometry(*context,target,q);
    report("Gameplay geometry",start,*context);
    require(imported && preserved && geometry,"Complete project collision validation failed");
}

}
int main(int argc,char** argv){std::cout<<std::unitbuf;if(argc<2||argc>4)return 2;const auto root=std::filesystem::temp_directory_path()/("azure-scene-exchange-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));const auto moved=std::filesystem::path(root.u8string()+"-moved");try{
 if (argc==4) {
     if (std::string_view(argv[1])!="--export-original-collision") return 2;
     checkOriginalCollision(std::filesystem::absolute(argv[3]),std::filesystem::absolute(argv[2]),true);
     return 0;
 }
 if (argc==3) {
     if (std::string_view(argv[1])=="--original-collision") {
         checkOriginalCollision(root,std::filesystem::absolute(argv[2]));
         std::filesystem::remove_all(root);return 0;
     }
     if (std::string_view(argv[1])=="--collision-paired") {checkPairedCollision(std::filesystem::absolute(argv[2]));return 0;}
     if (std::string_view(argv[1])=="--collision-residual") {checkResidualProject(std::filesystem::absolute(argv[2]));return 0;}
     if (std::string_view(argv[1])=="--collision-batch") {checkCollisionBatch(std::filesystem::absolute(argv[2]));return 0;}
     if (std::string_view(argv[1])=="--collision-coverage") {checkCoverageProject(std::filesystem::absolute(argv[2]));return 0;}
     const std::map<std::string,ProjectCheck> modes{{"--project-sync",ProjectCheck::SyncImport},
         {"--project-async",ProjectCheck::AsyncImport},{"--project-readback",ProjectCheck::SavedLevel}};
     const auto mode=modes.find(argv[1]);
     if (mode!=modes.end()) {
         checkProjectCollision(std::filesystem::absolute(argv[2]),mode->second);
         return 0;
     }
 }
 if (argc==3 && (std::string_view(argv[1])=="--mesh-sync" || std::string_view(argv[1])=="--mesh-async")) {
     checkImportedCollision(std::filesystem::absolute(argv[2]),std::string_view(argv[1])=="--mesh-async");
     return 0;
 }
 checkSurfaceUnion();
 checkClippedCorner();
 checkResidualSeam();
 Project::create(root,"Exchange");std::filesystem::copy_file(argv[1],root/"assets/panel.gltf");const auto source=root/"assets/room.azuresceneexchange";auto data=fixture();write(source,data);
 const auto proposal=readSceneExchange(source);require(proposal.scene.nodes.size()==3&&proposal.scene.resources.size()==1,"Shared instance resources remain shared");require(proposal.scene.nodes[0].translation[0]==1&&proposal.scene.nodes[1].translation[1]==2&&proposal.scene.nodes[1].scale[0]==-1,"Units, hierarchy and mirrored scale preserved");
 {auto lit=data;lit["lights"]=Json::array({{{"id","sun"},{"node","root"},{"type","directional"},{"shape",{{"direction",{0,0,-1}}}}}});write(source,lit);auto imported=readSceneExchange(source);
 require(imported.scene.lights.size()==1&&imported.scene.lights[0].shape.type==static_cast<LightKind>(2),"Scene exchange preserves directional light identity");write(source,data);}
 {auto bad=data;bad["nodes"][1]["id"]="unrepresentable-panel";bad["nodes"][1]["localTransform"]["matrix"]={1,0,0,0,.1,1,0,0,0,0,1,0,0,0,0,1};write(source,bad);
 bool contextual=false;try{readSceneExchange(source);}catch(const std::invalid_argument& error){const std::string message=error.what();contextual=message.find("unrepresentable-panel")!=std::string::npos&&message.find("shear")!=std::string::npos;}
 require(contextual,"Matrix rejection must retain invalid_argument, source node identity and original cause");write(source,data);}
 for(unsigned failure=0;failure<5;++failure){auto bad=data;if(failure==0)bad["schemaVersion"]=2;if(failure==1)bad["nodes"][1]["id"]="root";if(failure==2)bad["nodes"][0]["parent"]="left";if(failure==3)bad["resources"][0]["path"]="absent.gltf";if(failure==4)bad["resources"][0]["path"]="../outside.gltf";write(source,bad);bool rejected=false;try{readSceneExchange(source);}catch(const std::exception&){rejected=true;}require(rejected,"Invalid input rejected before mutation");}write(source,data);
 bool cancelled=false;try{readSceneExchange(source,[]{return true;});}catch(const std::exception&){cancelled=true;}require(cancelled,"Cancelled parse rejected");
 write(root/"assets/main.azurelevel",{{"schemaVersion",1},{"id","exchange-test"},{"sceneType","sample"},{"resources",Json::array()},{"nodes",Json::array()},{"lights",Json::array()}});
 Json project;{std::ifstream stream(root/"project.azureproject");stream>>project;}project["startupScene"]="assets:/main.azurelevel";write(root/"project.azureproject",project);
 // Keep the authored morph model for the ineligible-input check. Its base geometry
 // also supplies an independent rigid model for positive collision tests.
 Json rigidModel;
 std::ifstream(root/"assets/panel.gltf") >> rigidModel;
 for(auto& mesh:rigidModel.at("meshes")) {
     mesh.erase("weights");
     mesh.erase("extras");
     for(auto& primitive:mesh.at("primitives")) primitive.erase("targets");
 }
 write(root/"assets/rigid.gltf",rigidModel);
 auto context=EditorContext::openProject(root/"project.azureproject");EditorSession session(context);const auto before=context->documentContent();
 {auto changed=data;changed["nodes"][0]["name"]="Changed after parse";write(source,changed);EditTransaction transaction(*context);bool rejected=false;try{SceneImportService::apply(transaction.candidate(),proposal);}catch(const std::exception&){rejected=true;}require(rejected&&context->documentContent()==before,"Stale source fingerprint rejects complete transaction");write(source,data);}
 // Import options and explicit components travel in the existing exchange document.
 {
  auto input=data;
  input["collisionImport"]={{"mode","staticMesh"},{"includeLayers",{"structure"}},{"excludeNodes",{"ignored"}}};
  input["resources"].push_back({{"id","rigid"},{"path","rigid.gltf"}});
  input["nodes"][1]["layer"]="structure";
  auto morph=input["nodes"][1];
  morph["id"]="morph";
  input["nodes"].push_back(morph);
  input["nodes"][1]["meshRef"]="rigid";
  input["nodes"][2]["meshRef"]="rigid";
  auto moving=input["nodes"][0];
  moving["id"]="moving";
  moving["static"]=false;
  input["nodes"].push_back(moving);
  auto movingChild=input["nodes"][1];
  movingChild["id"]="movingChild";
  movingChild["parent"]="moving";
  input["nodes"].push_back(movingChild);
  auto excluded=input["nodes"][1];
  excluded["id"]="ignored";
  input["nodes"].push_back(excluded);
  auto authored=input["nodes"][1];
  authored["id"]="proxy";
  authored["components"]["azure.rigid-body"]={{"type","azure.rigid-body"},{"version",3},{"data",{{"shape","mesh"},{"mesh","assets:/rigid.gltf"}}}};
  input["nodes"].push_back(authored);
  write(source,input);
  auto ids=run(session,"scene.import",{{"path",source.u8string()}}).at("nodeMap");
  const auto components=context->runtimeComponents();
  const auto& left=components.at(ids.at("left").get<std::string>());
  require(left.contains("azure.rigid-body"),"Static mesh import must author a rigid body");
  require(left.at("azure.rigid-body").at("data").at("mesh")==context->assets().idForPath("assets:/rigid.gltf"),"Automatic mesh uses registered asset identity");
  require(components.at(ids.at("proxy").get<std::string>()).at("azure.rigid-body").at("data").at("mesh")=="assets:/rigid.gltf","Explicit mesh binding takes precedence");
  for(const auto key:{"ignored","right","morph","movingChild"})require(!components.at(ids.at(key).get<std::string>()).contains("azure.rigid-body"),"Layer and node filtering excludes automatic collision");
  const auto saved=context->documentContent();
  Json review={{"path",source.u8string()},{"nodes",{"proxy","ignored"}}};
  auto residual=run(session,"scene.collision-residual-preview",review);
  require(residual.at("changes")==0 && residual.at("reserved")==1 && context->documentContent()==saved,
          "Existing geometry and author exclusions must remain intact");
  auto byFace=review;
  byFace["sourceFaces"]={{"proxy",{0}},{"ignored",Json::array()}};
  const auto masked=run(session,"scene.collision-residual-preview",byFace);
  byFace["confirmation"]=masked.at("confirmation");
  byFace["sourceFaces"]["proxy"]=Json::array();
  require(!session.edit("scene.collision-residual-apply",byFace),"Residual confirmation must bind the source-face selection");
  byFace["sourceFaces"]["proxy"]={0,0};
  require(!session.edit("scene.collision-residual-preview",byFace),"Repeated source face must be rejected");
  review["confirmation"]=residual.at("confirmation");
  auto revised=input;revised["nodes"][0]["name"]="Concurrent change";write(source,revised);
  require(!session.edit("scene.collision-residual-apply",review) && context->documentContent()==saved,
          "An obsolete residual preview must never publish");
  write(source,input);
  require(run(session,"scene.collision-residual-apply",review).at("changes")==0,"Unchanged proxies are idempotent");
  auto sharedSurface=run(session,"scene.collision-coverage",{{"nodes",{ids.at("left")}},{"references",{ids.at("proxy")}}});
  const auto& identical=sharedSurface.at("members").at(0);
  require(identical.at("areaM2").get<double>()>0 && identical.at("nearCoveredM2").get<double>()>0.999999*identical.at("areaM2").get<double>(),
          "Matching source and proxy must cover the same surface");
  auto marked=input;
  marked["collisionImport"].erase("includeLayers");
  marked["collisionImport"]["includeRoots"]={"root","moving"};
  marked["collisionImport"]["coveredNodes"]={"morph"};
  write(source,marked);
  const Json selection={{"path",source.u8string()}};
  auto preview=run(session,"scene.collision-preview",selection);
  require(context->documentContent()==saved && preview.at("changes")==1,"Preview should select only the unbound rigid instance");
  require(preview.at("summary").at("covered").at("instances")==1,"Covered mesh lost its reason");
  {
      auto changed=marked;
      changed["nodes"][0]["name"]="Changed after batch preview";
      write(source,changed);
      EditorSession other(context);
      run(other,"scene.collision-preview",selection);
      require(!session.edit("scene.collision-apply",selection) && context->documentContent()==saved,
              "A concurrent preview must not replace this session's obsolete collision snapshot");
      write(source,marked);
      run(session,"scene.collision-preview",selection);
      const auto modelPath=root/"assets/rigid.gltf";
      std::ofstream(modelPath,std::ios::app) << '\n';
      require(!session.edit("scene.collision-apply",selection) && context->documentContent()==saved,
              "A changed mesh must invalidate the preview before any binding is published");
      auto external=rigidModel;
      external["buffers"].push_back({{"byteLength",4},{"uri","batch-external.bin"}});
      const auto buffer=root/"assets/batch-external.bin";
      std::ofstream(buffer,std::ios::binary) << "abcd";
      write(modelPath,external);
      run(session,"scene.collision-preview",selection);
      std::ofstream(buffer,std::ios::binary) << 'a';
      require(!session.edit("scene.collision-apply",selection) && context->documentContent()==saved,
              "A model with an external buffer requires complete validation on apply");
      write(modelPath,rigidModel);
      run(session,"scene.collision-preview",selection);
  }
  auto invalidSelection=selection;
  invalidSelection["nodes"]={"right","absent"};
  require(!session.edit("scene.collision-apply",invalidSelection) && context->documentContent()==saved,
          "An invalid batch member must roll back every binding");
  {
      EditTransaction local(*context);
      auto& edited=local.candidate();
      const auto& nodes=edited.scene().nodes;
      const auto it=std::find_if(nodes.begin(),nodes.end(),[&](const SceneNode& n){return n.id==ids.at("left");});
      require(it!=nodes.end(),"Missing local edit target");
      const auto index=static_cast<std::size_t>(it-nodes.begin());
      edited.selectNode(index);
      edited.removeGameplayComponent("azure.rigid-body");
      const auto beforeConflict=edited.documentContent();
      auto blocked=SceneImportService::collisionBindings(edited,selection,false);
      require(blocked.at("summary").at("conflict").at("instances")==1,"Deleted local body was not reported");
      bool rejected=false;
      try { SceneImportService::collisionBindings(edited,selection,true); } catch(const EditRejection&) { rejected=true; }
      require(rejected && beforeConflict==edited.documentContent(),"A conflicting body must block unrelated writes");
      edited.removeNode(index);
      auto missing=SceneImportService::collisionBindings(edited,selection,false);
      require(missing.at("summary").at("deletedOrUnmapped").at("instances")==1,"Deleted draw must remain absent");
  }
  const auto version=session.edits().version();
  const auto interrupted=session.edits().executeBatch({
      {"valid","scene.collision-apply",selection,version,{}},
      {"conflict","scene.collision-apply",invalidSelection,version,{}}});
  require(!interrupted && context->documentContent()==saved && session.edits().version()==version,
          "A rejected second selection must roll back the first collision edit and its baseline");
  run(session,"scene.collision-apply",selection);
  require(run(session,"scene.collision-preview",selection).at("changes")==0,"Repeated batch must be empty");
  run(session,"history.undo");
  require(context->documentContent()==saved,"Undo must restore local nodes and import baseline");
  write(source,input);
  run(session,"scene.import",{{"path",source.u8string()}});
  require(context->documentContent()==saved,"Repeating collision import preserves components and mappings");
  auto invalidProxy=input;
  invalidProxy["nodes"].back()["components"]["azure.rigid-body"]["data"]["mesh"]="assets:/panel.gltf";
  write(source,invalidProxy);
  require(!session.edit("scene.import",{{"path",source.u8string()}}) && context->documentContent()==saved,
          "An authored morph mesh must reject without altering the prior import");
  input["collisionImport"]["includeLayers"]=1;
  write(source,input);
  require(!session.edit("scene.import",{{"path",source.u8string()}})&&context->documentContent()==saved,"Invalid options roll back the import");
  run(session,"history.undo");
  write(source,data);
 }
 const auto imported=run(session,"scene.import",{{"path",source.u8string()}});const auto mapping=imported.at("nodeMap");const auto left=mapping.at("left").get<std::string>();const auto after=context->documentContent();require(context->scene().nodes.size()==before.at("nodes").size()+3,"Production operation inserts scene nodes");
 {auto bad=data;bad["nodes"][0]["parent"]="left";write(source,bad);require(!session.edit("scene.import",{{"path",source.u8string()}}),"Production operation rejects cyclic parent chain");require(context->documentContent()==after,"Rejected parse leaves complete document unchanged");write(source,data);}
 run(session,"history.undo");require(context->documentContent()==before,"Single transaction undo restores source mapping and nodes");run(session,"history.redo");require(context->documentContent()==after,"Redo restores import");
 const auto count=context->scene().nodes.size();run(session,"scene.import",{{"path",source.u8string()}});require(context->scene().nodes.size()==count,"Reimport preserves identity without duplicates");
 for(std::size_t i=0;i<context->scene().nodes.size();++i)if(context->scene().nodes[i].id==left)context->selectNode(i);
 context->setGizmoTranslation({9,0,0});const auto edited=context->documentContent();require(!session.edit("scene.import",{{"path",source.u8string()}}),"Reimport detects local edits");require(context->documentContent()==edited,"Conflict leaves document untouched");
 run(session,"history.undo");data["nodes"][1]["localTransform"]["translation"]={0,300,0};write(source,data);run(session,"scene.import",{{"path",source.u8string()}});run(session,"document.save");
 auto reopened=EditorContext::openProject(root/"project.azureproject");EditorSession reopenedSession(reopened);require(reopened->levelDocument().contains("sceneImports"),"Source mapping persists through save reopen");run(reopenedSession,"scene.import",{{"path",source.u8string()}});
 const auto stable=reopened->documentContent();run(reopenedSession,"scene.import-start",{{"path",source.u8string()}});for(unsigned i=0;i<1000;++i){reopenedSession.pollTasks();bool running=false;for(const auto& task:reopenedSession.tasks().report())running|=task.at("state")=="running";if(!running)break;std::this_thread::sleep_for(std::chrono::milliseconds(2));}require(reopened->documentContent()==stable,"Async UI path commits equivalent proposal");require(reopenedSession.tasks().report().back().at("state")=="completed","Async task completed successfully");
 const auto task=run(reopenedSession,"scene.import-start",{{"path",source.u8string()}}).at("task");run(reopenedSession,"tasks.cancel",{{"id",task}});for(unsigned i=0;i<100;++i){reopenedSession.pollTasks();std::this_thread::sleep_for(std::chrono::milliseconds(2));}require(reopened->documentContent()==stable,"Async cancellation leaves scene unchanged");
 require(reopenedSession.tasks().report().back().at("state")=="cancelled","Task records cancellation");
 run(reopenedSession,"scene.import-start",{{"path",(root/"assets/missing.azuresceneexchange").u8string()}});for(unsigned i=0;i<100;++i){reopenedSession.pollTasks();std::this_thread::sleep_for(std::chrono::milliseconds(2));}require(reopenedSession.tasks().report().back().at("state")=="failed"&&reopened->documentContent()==stable,"Async read failure leaves document intact");
 std::filesystem::copy(root,moved,std::filesystem::copy_options::recursive);auto relocated=EditorContext::openProject(moved/"project.azureproject");EditorSession relocatedSession(relocated);run(relocatedSession,"scene.import",{{"path",(moved/"assets/room.azuresceneexchange").u8string()}});require(relocated->scene().nodes.size()==reopened->scene().nodes.size(),"Directory move keeps source identity and references");
 if(argc==3){const auto exchange=std::filesystem::path(argv[2]);std::filesystem::copy(exchange.parent_path(),root/"assets/blender-package",std::filesystem::copy_options::recursive);reopened->assets().refresh();const auto result=run(reopenedSession,"scene.import",{{"path",(root/"assets/blender-package"/exchange.filename()).u8string()}});require(result.at("resources")==1&&result.at("nodeMap").size()==5,"Real Blender export imports shared mesh, hierarchy, camera and light");run(reopenedSession,"document.save");auto realReopen=EditorContext::openProject(root/"project.azureproject");require(realReopen->scene().lights.size()==1,"Real Blender light survives reopen");std::cout<<"Real Blender scene exchange passed\n";}
 {auto closing=EditorContext::openProject(root/"project.azureproject");EditorSession closingSession(closing);run(closingSession,"scene.import-start",{{"path",source.u8string()}});}
 std::cout<<"Scene exchange parser, transactions, async import, cancellation, reimport and relocation passed\n";std::filesystem::remove_all(root);std::filesystem::remove_all(moved);return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\nEvidence: "<<root<<'\n';return 1;}}

