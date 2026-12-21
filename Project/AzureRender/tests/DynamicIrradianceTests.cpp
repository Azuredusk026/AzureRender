#include "render/SceneIndirectLight.hpp"
#include "runtime/ComponentRegistry.hpp"
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace azurerender;
namespace {
void check(bool value,const char* text) { if (!value) throw std::runtime_error(text); }
template<class F> void rejects(F&& f) {
    try { f(); } catch (const std::exception&) { return; }
    throw std::runtime_error("Expected invalid irradiance input");
}

DynamicIrradianceSettings fixture() {
    DynamicIrradianceSettings s;
    s.origin={0,0,1};
    s.responseSeconds=0;
    s.patches.push_back({{0,0,0},{1,0,0},{0,1,0},{.6F,.3F,0}});
    return s;
}
scene::SceneLightDesc lamp() {
    scene::SceneLightDesc light;
    light.position={0,0,2};
    light.radius=6;
    return light;
}

void transport() {
    auto s=fixture();
    auto point=lamp();
    DynamicIrradiance grid(s);
    grid.update({point},{},1./60);
    const auto original=grid.rows();
    check(grid.transportLinks()==8 && original.size()==26,"eight cells and tail metadata");
    check(original[24]==DynamicIrradiance::Row{0,0,1,1} && original.back()==DynamicIrradiance::Row{2,2,2,1},"metadata");
    const auto flux=original[0][3];
    check(flux>0 && original[0][2]<0 && original[0][0]==0 && original[0][1]==0,"directional transfer");
    check(flux==2*original[1][3] && original[2][3]==0,"patch spectral response");
    point.position[2]=3;
    grid.update({point},{},0);
    check(grid.rows()[0][3]<flux && grid.rows()[0][3]>0,"moving light");
    point.position[2]=-2;
    grid.update({point},{},0);
    check(grid.rows()[0][3]==0,"back face");
    point=lamp();
    point.shape.receivers.surfaces=false;
    grid.update({point},{},0);
    check(grid.rows()[0][3]==0,"receiver filtering");
    point=lamp();
    point.shape.type=LightKind::Directional;
    point.shape.direction={0,0,-1};
    grid.update({point},{},0);
    check(grid.rows()[0][3]>flux,"directional illumination");
    point.shape.type=LightKind::Spot;
    grid.update({point},{},0);
    check(grid.rows()[0][3]>0,"inside spot");
    point.shape.direction={0,0,1};
    grid.update({point},{},0);
    check(grid.rows()[0][3]==0,"outside spot");

    grid.update({lamp()},{{{0,0,1.5F},.1F,1}},0);
    check(grid.rows()[0][3]==0,"direct occlusion");
    grid.update({lamp()},{{{0,0,1.5F},.1F,.5F}},0);
    check(std::abs(grid.rows()[0][3]-.5F*flux)<1e-6F,"partial visibility");
    grid.update({lamp()},{{{3,0,1.5F},.1F,1}},0);
    check(grid.rows()==original,"moving blocker");
    s.patches[0].emission={1,0,0};
    DynamicIrradiance emitter(s);
    emitter.update({},{},0);
    check(emitter.rows()[0][3]>0 && emitter.rows()[1][3]==0,"self emission");
    emitter.update({},{{{0,0,.5F},.15F,1}},0);
    check(emitter.rows()[0][3]==0,"indirect occlusion");
    s.patches.push_back({{0,0,.5F},{1,0,0},{0,1,0}});
    DynamicIrradiance occluded(s);
    occluded.update({},{},0);
    check(occluded.rows()[0][3]==0,"static occlusion");
    s.patches.back()={{0,0,3},{1,0,0},{0,-1,0}};
    s.bounces=1;
    DynamicIrradiance one(s);
    s.bounces=2;
    DynamicIrradiance two(s);
    one.update({},{},0); two.update({},{},0);
    check(two.rows()[0][3]>one.rows()[0][3] && two.rows()[0][2]>one.rows()[0][2],"secondary bounce");
}

void projectedVisibility() {
    auto s=fixture();
    s.patches[0].emission={1,.5F,.25F};
    s.origin={-3,-3,-1};
    s.dimensions={7,7,5};
    s.bounces=2;
    // A second transparent blocker forces the full segment calculation.
    using Sphere=DynamicIrradiance::Sphere;
    const Sphere bypass{{1,1,1},1,0};
    DynamicIrradiance narrow(s),full(s);
    const auto compare=[&](const Sphere& obstacle) {
        narrow.update({}, {obstacle},1./60);
        full.update({}, {obstacle,bypass},1./60);
        check(narrow.rows()==full.rows(),"Projected blocker rejection changed transport");
    };
    compare({{0,0,0},1,1});
    compare({{0,0,-1},.5F,1});
    compare({{0,0,2},1,.25F});
    compare({{0,0,1},1.e-24F,1});
    for (int k=-20;k<=20;++k) {
        const float step=static_cast<float>(k)*.000001F;
        compare({{.5F+step,0,1},.5F,.8F});
        compare({{1.F+step,1.F,3.F},1.F,.5F});
    }
    check(narrow.rows()[3*(3*7+3)]==DynamicIrradiance::Row{},"Back-facing probes must remain empty");
    compare({{0,0,.5F},.25F,1});
    const auto middle=3*(2*49+3*7+3);
    check(narrow.rows()[middle][3]==0,"Occluded cell leaked");
    compare({{0,0,2},.5F,1});
    check(narrow.rows()[middle][3]>0,"Probe endpoint must bound visibility");
}

void linkReuse() {
    auto settings=fixture();
    settings.patches.push_back({{0,0,1.5F},{1,0,0},{0,1,0}});
    DynamicIrradiance cache(settings);
    auto light=lamp();
    light.position[2]=.75F;
    cache.update({light},{},0);
    const auto nearLight=cache.rows();
    check(nearLight[0][3]>0,"Light on the receiver side must pass");
    light.position[2]=2.25F;
    cache.update({light},{},0);
    check(cache.rows()[0][3]==0,"Same direction with longer displacement must hit the patch");
    light.position[2]=.75F;
    cache.update({light},{},0);
    check(cache.rows()==nearLight,"Returning light reused a stale blocker");
    light.intensity*=.25F;
    cache.update({light},{},0);
    check(cache.rows()[0][3]==nearLight[0][3]*.25F,"Changing intensity must refresh incident flux");
    std::vector<scene::SceneLightDesc> lights(65,light);
    for(std::size_t i=0;i<64;++i) lights[i].enabled=false;
    cache.update(lights,{},0);
    check(cache.rows()[0][3]==nearLight[0][3]*.25F,"Lights beyond the cache must remain visible");

    auto glow=fixture();
    glow.patches.front().emission={1,1,1};
    DynamicIrradiance emit(glow);
    emit.update({},{},0);
    const auto bright=emit.rows();
    std::vector<DynamicIrradiance::Sphere> blockers(8,{{-3,2,.5F},.1F,1});
    blockers[7]={{0,0,.5F},.25F,.5F};
    blockers[2]={{0,0,.4F},.25F,.25F};
    emit.update({},blockers,0);
    const auto dim=emit.rows();
    check(std::abs(dim[0][3]-bright[0][3]*.375F)<1.e-6F,"Overlapping blocker transmission differs");
    blockers[7].opacity=1;
    emit.update({},blockers,0);
    check(emit.rows()[0][3]==0,"Opacity-only blocker change ignored");
    blockers.resize(2);
    emit.update({},blockers,0);
    check(emit.rows()==bright,"Removing blockers did not restore the target");
    blockers.resize(9);
    rejects([&]{emit.update({},blockers,0);});

    glow.responseSeconds=.5F;
    DynamicIrradiance history(glow);
    history.update({},{},0);
    blockers={{{0,0,.5F},.2F,1}};
    history.update({},blockers,.1);
    const float fading=history.rows()[0][3];
    history.update({},blockers,.1);
    check(history.rows()[0][3]<fading && history.rows()[0][3]>0,"A reused target must still integrate");
    history.update({},blockers,0,true);
    check(history.rows()[0][3]==0,"Reset did not publish an unchanged target");
}

void continuity() {
    auto s=fixture(); s.responseSeconds=.1F;
    DynamicIrradiance a(s),b(s);
    for(auto* grid:{&a,&b}) grid->update({lamp()},{},0);
    const auto original=a.rows()[0][3];
    a.update({},{},.1); b.update({},{},.05); b.update({},{},.05);
    check(std::abs(a.rows()[0][3]/original-std::exp(-1.F))<1e-5F,"response time");
    check(std::abs(a.rows()[0][3]-b.rows()[0][3])<1e-7F,"frame-rate invariance");
    a.update({},{},0,true);
    check(a.rows()[0][3]==0,"clear history");
    rejects([&]{a.update({},{},-1);});
    rejects([&]{a.update({},{{{},0,1}},1);});
    rejects([&]{auto invalid=s;invalid.spacing=std::numeric_limits<float>::quiet_NaN();invalid.validate();});
    rejects([&]{auto invalid=s;invalid.patches[0].v[0]=1;invalid.validate();});
    rejects([&]{auto invalid=s;invalid.patches[0].albedo[1]=1.001F;invalid.validate();});
    rejects([&]{auto invalid=s;invalid.dimensions={64,64,64};invalid.validate();});
    rejects([&]{auto invalid=s;invalid.dimensions={16,16,16};invalid.patches.resize(64,s.patches[0]);invalid.validate();});
}

void sceneIntegration() {
    const auto registry=makeRuntimeComponentRegistry();
    scene::SceneDescription scene;
    check(!SceneIndirectLight::create(scene),"no default field");
    const auto node=[&](const char* name,const char* type,auto position,auto edit) {
        auto envelope=registry.defaults(type);
        edit(envelope["data"]);
        auto& n=scene.nodes.emplace_back();
        n.id=name; n.translation=position;
        n.renderComponents=registry.projectRenderComponents(nlohmann::json{{type,envelope}});
    };
    using V=internal::Vector3;
    node("grid",scene::IndirectLightGrid::kTypeId,V{0,0,1},[](auto& d){
        d["enabled"]=true; d["sizeX"]=d["sizeY"]=d["sizeZ"]=2; d["responseSeconds"]=0;
    });
    rejects([&]{SceneIndirectLight::create(scene);});
    node("surface",scene::DiffuseReflector::kTypeId,V{},[](auto& d){d["albedo"]={.8F,.1F,0};});
    node("blocker",scene::IndirectLightBlocker::kTypeId,V{0,0,1.5F},[](auto& d){d["radius"]=.15F;});
    scene.lights.push_back(lamp());
    scene.nodes.back().visible=false;
    auto field=SceneIndirectLight::create(scene);
    check(field && field->linkCount()==8,"published field");
    const auto advance=[&](bool lights=true){
        field->update(scene,scene::resolveNodeWorldTransforms(scene),1./60,lights);
        return field->rows()[0][3];
    };
    check(advance()==0,"initial blocker position");
    scene.nodes.back().resourceId="hidden-draw";
    check(advance()>0,"invisible geometry cannot block light");
    scene.nodes.back().visible=true;
    check(advance()==0,"visible blocker restored");
    scene.nodes.back().translation[0]=3;
    check(advance()>0 && advance(false)==0,"synchronized transform and global light flag");
    scene.nodes.push_back(scene.nodes.front());
    rejects([&]{SceneIndirectLight::create(scene);});
}
} // namespace

int main() {
    transport();
    projectedVisibility();
    continuity();
    linkReuse();
    sceneIntegration();
    std::cout<<"Dynamic irradiance tests passed\n";
}
