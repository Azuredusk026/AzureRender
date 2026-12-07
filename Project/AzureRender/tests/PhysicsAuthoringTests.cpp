#include "runtime/PhysicsWorld.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "runtime/GameComponents.hpp"
#include "runtime/Level.hpp"
#include "runtime/physics/PhysicsShapeFactory.hpp"
#include <fstream>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
using namespace azurerender;
void require(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
void install(RuntimeLifecycle& runtime,const char* node,const char* type,Json data){auto envelope=runtimeComponentRegistry().defaults(type);envelope["data"].update(data);runtimeComponentRegistry().install(type,runtime.world(),runtime.entity(node),envelope);}
void checkParentedStaticMesh() {
    SceneDocument scene;
    SceneNode root, frame, surface;
    root.id="room";
    root.translation={10,3,0};
    root.scale={-1,1,1};
    frame.id="frame";
    frame.parentId=root.id;
    frame.translation={2,0,0};
    surface.id="surface";
    surface.parentId=frame.id;
    scene.nodes={root,frame,surface};
    RuntimeLifecycle runtime;
    runtime.loadScene(scene);
    install(runtime,"surface","azure.rigid-body",{{"shape","mesh"},{"mesh","panel"}});
    runtime.start();
    PhysicsWorld physics;
    physics.setMeshResolver([](const auto&){return CollisionMesh{{{{0,0,0},{0,0,2},{2,0,0}}}};});
    const auto hitAt=[&](float x){
        const auto hit=physics.raycast({x,8,.5F},{0,-10,0});
        return hit && hit->entity==runtime.entity("surface") && std::abs(hit->fraction-.5F)<.001F;
    };
    physics.step(runtime,1.F/60,{});
    require(hitAt(7.5F),"Nested reflected mesh must hit at authored world position");
    require(!physics.raycast({.5F,8,.5F},{0,-10,0}),"Mesh leaves its local origin clear");
    auto* parent=runtime.world().tryGet<ecs::TransformComponent>(runtime.entity("room"));
    parent->translation[0]+=12;
    parent->scale[0]=-2;
    physics.step(runtime,1.F/60,{});
    require(hitAt(15.5F) && !hitAt(7.5F),"Parent edit must update mesh placement and scale");
}
// Run against a small exported prefab, its mounted collision model and reference rays.
void checkSavedPrefab(const std::filesystem::path& folder,const std::filesystem::path& saved) {
    Project project;
    project.file=folder/"project.azureproject";
    project.mounts["assets"]=folder;
    AssetDatabase assets(project);
    const auto level=Level::load(folder/"scene.azurelevel",assets);
    level.save(saved);
    const auto reopened=Level::load(saved,assets);
    RuntimeLifecycle runtime;
    runtime.loadScene(reopened.scene);
    for (const auto& [id,components] : reopened.components)
        installComponents(runtime.world(),runtime.entity(id),components);
    runtime.start();
    PhysicsWorld physics;
    physics.setMeshResolver(collisionMeshAssets(assets));
    physics.step(runtime,1.F/60,{});
    Json probes;
    std::ifstream input(folder/"rays.json");
    input >> probes;
    const auto target=runtime.entity(probes.at("entity").get<std::string>());
    require(target!=ecs::kInvalidEntity,"Expected prefab mesh after reopen");
    for (const auto& ray : probes.at("rays")) {
        const auto hit=physics.raycast(ray.at("origin"),ray.at("delta"));
        if (ray.at("fraction").is_null()) {
            require(!hit,"Expected clear passage after reopen");
        } else {
            require(hit && hit->entity==target,"Expected prefab mesh ray hit");
            std::cout<<"reopened mesh hit fraction="<<hit->fraction<<'\n';
            require(std::abs(hit->fraction-ray.at("fraction").get<float>())<.002F,
                    "Reopened collision surface differs from authored position");
        }
    }
}
int main(int argc,char** argv){try{
    if (argc==4 && std::string_view(argv[1])=="--check-prefab") {
        checkSavedPrefab(std::filesystem::absolute(argv[2]),argv[3]);
        return 0;
    }
    checkParentedStaticMesh();
    auto envelope=runtimeComponentRegistry().defaults("azure.rigid-body");
    require(envelope.at("data").contains("shape"),"Rigid bodies must expose configurable collision shapes");
    RuntimeLifecycle runtime;SceneDocument scene;
    for(const auto* id:{"ground","ball","capsule","arm","anchor","hinge"}){SceneNode node;node.id=id;node.translation={0,4,0};scene.nodes.push_back(node);}
    scene.nodes[0].translation={0,-1,0};scene.nodes[4].translation={0,4,0};scene.nodes[3].translation={1,4,0};runtime.loadScene(scene);runtime.start();
    install(runtime,"ground","azure.rigid-body",{{"halfExtent",{10,1,10}}});
    install(runtime,"ball","azure.rigid-body",{{"shape","sphere"},{"radius",.4},{"dynamic",true}});
    runtime.world().tryGet<ecs::TransformComponent>(runtime.entity("ball"))->translation[0]=-3;
    install(runtime,"capsule","azure.rigid-body",{{"shape","capsule"},{"radius",.3},{"halfHeight",.6},{"dynamic",true}});
    runtime.world().tryGet<ecs::TransformComponent>(runtime.entity("capsule"))->translation[0]=3;
    install(runtime,"anchor","azure.rigid-body",{{"halfExtent",{.1,.1,.1}}});
    install(runtime,"arm","azure.rigid-body",{{"halfExtent",{1,.1,.1}},{"dynamic",true}});
    install(runtime,"hinge","azure.hinge",{{"bodyA","anchor"},{"bodyB","arm"},{"anchorA",{0,0,0}},{"anchorB",{-1,0,0}},{"axis",{0,0,1}},{"normal",{1,0,0}},{"minimumAngle",-60},{"maximumAngle",60}});
    PhysicsWorld physics;
    for(int i=0;i<180;++i)physics.step(runtime,1.F/60,{});
    const auto ball=runtime.world().tryGet<ecs::TransformComponent>(runtime.entity("ball"))->translation;
    const auto capsule=runtime.world().tryGet<ecs::TransformComponent>(runtime.entity("capsule"))->translation;
    const auto arm=runtime.world().tryGet<ecs::TransformComponent>(runtime.entity("arm"))->translation;
    std::cout<<"ball="<<ball[1]<<" capsule="<<capsule[1]<<" arm="<<arm[1]<<'\n';
    require(ball[1]>.35F&&ball[1]<.5F,"Sphere lands on floor");
    require(capsule[1]>.8F&&capsule[1]<1.F,"Capsule lands on floor");
    require(arm[1]>2.9F&&arm[1]<4.1F,"Hinge keeps arm attached");
    runtime.world().destroyEntity(runtime.entity("anchor"));physics.step(runtime,1.F/60,{});
    require(physics.constraintCount()==0,"Deleted endpoint releases its constraint before the body");
    install(runtime,"ground","azure.rigid-body",{{"shape","mesh"},{"mesh","fixture-mesh"}});
    auto* floor=runtime.world().tryGet<ecs::TransformComponent>(runtime.entity("ground"));floor->translation={20,0,0};floor->scale={-1,1,1};
    physics.setMeshResolver([](const std::string& reference){require(reference=="fixture-mesh","Mesh resolver receives a content reference");return CollisionMesh{{{{0,0,0},{0,0,2},{2,0,0}}}};});
    physics.step(runtime,1.F/60,{});const auto meshHit=physics.raycast({19.5F,5,.5F},{0,-10,0});
    require(meshHit&&meshHit->entity==runtime.entity("ground")&&std::abs(meshHit->fraction-.5F)<.001F,"Reflected static mesh uses actual triangles with corrected winding");
    RuntimeLifecycle reopened;
    SceneDocument authored;
    SceneNode staticMesh;
    staticMesh.id="mesh";
    authored.nodes.push_back(staticMesh);
    const auto installMesh=[](RuntimeLifecycle& level){
        install(level,"mesh","azure.rigid-body",{{"shape","mesh"},{"mesh","fixture-mesh"}});
    };
    reopened.loadScene(authored);
    installMesh(reopened);
    reopened.start();
    PhysicsWorld reopenPhysics;
    float height=0;
    bool brokenMesh=false;
    int resolves=0;
    reopenPhysics.setMeshResolver([&](const std::string& reference){
        require(reference=="fixture-mesh","Mesh binding uses the authored reference");
        ++resolves;
        if(brokenMesh) return CollisionMesh{{{{0,0,0},{0,0,0},{0,0,0}}}};
        return CollisionMesh{{{{0,height,0},{0,height,2},{2,height,0}}}};
    });
    const auto* reuse=std::getenv("AZURERENDER_REUSE_VALIDATED_PHYSICS_SHAPES");
    const auto resolvesPerRevision=reuse&&std::string_view(reuse)=="0"?2:1;
    reopenPhysics.step(reopened,1.F/60,{});
    require(resolves==resolvesPerRevision,"Physics validation should resolve each mesh once per revision when reuse is enabled");
    height=2;
    reopened.replaceScene(authored,installMesh);
    reopenPhysics.step(reopened,1.F/60,{});
    const auto restoredHit=reopenPhysics.raycast({.5F,5,.5F},{0,-10,0});
    require(resolves==2*resolvesPerRevision&&restoredHit&&std::abs(restoredHit->fraction-.3F)<.001F,
        "A new revision reloads collision geometry even when its reference is unchanged");
    SceneDocument destination=authored;
    destination.sceneId="destination";
    reopened.replaceScene(destination,installMesh);
    brokenMesh=true;
    bool failedValidation=false;
    try { reopenPhysics.step(reopened,1.F/60,{}); }
    catch(const std::invalid_argument&) { failedValidation=true; }
    const auto afterFailure=reopenPhysics.raycast({.5F,5,.5F},{0,-10,0});
    require(failedValidation&&afterFailure&&std::abs(afterFailure->fraction-.3F)<.001F,
        "Invalid replacement geometry must leave the prior physics world queryable");
    brokenMesh=false;
    height=3;
    reopenPhysics.step(reopened,1.F/60,{});
    const auto afterRetry=reopenPhysics.raycast({.5F,5,.5F},{0,-10,0});
    require(afterRetry&&std::abs(afterRetry->fraction-.2F)<.001F,
        "A repaired destination must build its updated collision shape on retry");
    destination.nodes.front().scale={1,2,1};
    reopened.replaceScene(destination,installMesh);
    reopenPhysics.step(reopened,1.F/60,{});
    const auto scaledHit=reopenPhysics.raycast({.5F,10,.5F},{0,-10,0});
    require(scaledHit&&std::abs(scaledHit->fraction-.4F)<.001F,
        "Reopening with the same geometry but a different scale must rebuild its shape");
    // Verify fingerprint cache skips disk resolution on unchanged reopen, invalidates on fingerprint change,
    // and prepareSceneQueries + step only synchronizes once per revision.
    {
        RuntimeLifecycle fpRuntime;
        fpRuntime.loadScene(authored);
        installMesh(fpRuntime);
        fpRuntime.start();
        PhysicsWorld fpPhysics;
        int fpResolves = 0;
        std::uint64_t fpToken = 1;
        float fpHeight = 1.0F;
        fpPhysics.setMeshResolver(
            [&](const std::string&) {
                ++fpResolves;
                return CollisionMesh{{{{0,fpHeight,0},{0,fpHeight,2},{2,fpHeight,0}}}};
            },
            [&](const std::string& ref) -> std::optional<CollisionMeshFingerprint> {
                return CollisionMeshFingerprint{ref, 128, static_cast<std::int64_t>(fpToken), fpToken};
            });
        fpPhysics.validateScene(fpRuntime);
        require(fpResolves == 1, "Initial validateScene resolves once");
        fpPhysics.prepareSceneQueries(fpRuntime);
        require(fpResolves == 1, "prepareSceneQueries reuses validated fingerprinted shape without disk reload");
        fpPhysics.step(fpRuntime, 1.F / 60, {});
        require(fpResolves == 1, "First step after prepareSceneQueries must not re-synchronize or reload");
        fpRuntime.replaceScene(authored, installMesh);
        fpPhysics.prepareSceneQueries(fpRuntime);
        fpPhysics.step(fpRuntime, 1.F / 60, {});
        require(fpResolves == 1, "Unchanged fingerprint reopen reuses cached shape with zero resolves");
        fpToken = 2;
        fpHeight = 3.0F;
        fpRuntime.replaceScene(authored, installMesh);
        fpPhysics.prepareSceneQueries(fpRuntime);
        fpPhysics.step(fpRuntime, 1.F / 60, {});
        const auto updatedHit = fpPhysics.raycast({.5F, 5.F, .5F}, {0, -10.F, 0});
        require(fpResolves == 2 && updatedHit && std::abs(updatedHit->fraction - .2F) < .001F,
            "Changed fingerprint invalidates cached shape and rebuilds once");
    }
    auto invalidBody=runtimeComponentRegistry().defaults("azure.rigid-body");invalidBody["data"].update({{"shape","mesh"},{"mesh","fixture-mesh"},{"dynamic",true}});
    bool invalidMesh=false;try{runtimeComponentRegistry().validate("azure.rigid-body",invalidBody);}catch(const std::exception&){invalidMesh=true;}
    require(invalidMesh,"Dynamic triangle meshes are rejected before Jolt");
    RuntimeLifecycle door;SceneDocument mechanism;
    for(const auto* id:{"frame","panel","joint"}){SceneNode n;n.id=id;n.translation={0,2,0};mechanism.nodes.push_back(n);}
    mechanism.nodes[1].translation={1,2,0};door.loadScene(mechanism);door.start();
    install(door,"frame","azure.rigid-body",{{"halfExtent",{.1,1,.1}}});
    install(door,"panel","azure.rigid-body",{{"halfExtent",{1,1,.1}},{"dynamic",true}});
    install(door,"joint","azure.hinge",{{"bodyA","frame"},{"bodyB","panel"},{"anchorB",{-1,0,0}},{"minimumAngle",-15},{"maximumAngle",100}});
    PhysicsWorld doorPhysics;for(int i=0;i<180;++i)doorPhysics.step(door,1.F/60,{});
    const auto panel=door.world().tryGet<ecs::TransformComponent>(door.entity("panel"))->translation;
    require(doorPhysics.constraintCount()==1&&std::abs(panel[1]-2)<.03F,"Vertical-axis door remains attached using the shared hinge contract");
    const auto angle=doorPhysics.hingeAngle(door.entity("joint"));require(angle&&*angle>=-15.1F&&*angle<=100.1F,"Door hinge respects angle limits");
    auto bad=runtimeComponentRegistry().defaults("azure.hinge");bad["data"]["axis"]={0,0,0};
    bool rejected=false;try{runtimeComponentRegistry().validate("azure.hinge",bad);}catch(const std::exception&){rejected=true;}
    require(rejected,"Invalid axis must be rejected before authoring");
    std::cout<<"Sphere, capsule, reflected mesh, arm/door hinges, endpoint deletion and authoring validation passed\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
