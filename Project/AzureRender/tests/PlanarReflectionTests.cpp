#include "render/PlanarReflectionView.hpp"
#include "runtime/ComponentRegistry.hpp"
#include <iostream>
#include <limits>

using namespace azurerender;
using namespace azurerender::internal;

namespace {
void check(bool ok,const char* reason) { if(!ok) throw std::runtime_error(reason); }
template<class F> void rejects(F f) {
    try { f(); } catch(const std::exception&) { return; }
    throw std::runtime_error("Expected rejection");
}
void near(Vector3 a,Vector3 b) { check(vectorLength(subtract(a,b))<1e-5F,"Mirror transform"); }

void coverage() {
    const std::vector<std::vector<float>> values{{1.F,.25F},{0.F,.75F}};
    check(planarNodeOpacity({}, 9, 12)==1.F,"No authored opacity");
    check(planarNodeOpacity(values, 1, UINT32_MAX)==1.F,"No primitive node");
    check(planarNodeOpacity(values, 1, 0)==0.F,"Hidden primitive");
    check(planarNodeOpacity(values, 0, 1)==.25F,"Reflected coverage");
    check(planarNodeOpacity(values, 1, 1)==.75F,"Snapshot offset");
    rejects([&]{planarNodeOpacity(values, 2, 0);});
    rejects([&]{planarNodeOpacity(values, 1, 2);});
    rejects([]{planarNodeOpacity({{1.25F}}, 0, 0);});
}

void mirror() {
    const Vector3 camera{0,1.25F,5};
    const auto projection=perspective(.87266463F,16.F/9,.1F,100.F);
    const auto vp=multiply(projection,lookAt(camera,{0,-.57F,0},{0,1,0}));
    auto transform=multiply(translation(0,0,-1),rotationX(1.57079633F));
    scene::PlanarReflector plane;
    plane.width=10; plane.height=10;
    const auto view=[&]{return PlanarReflectionView::make(plane,transform,camera,vp);};
    check(!view(),"Default disabled");
    plane.enabled=true;
    const auto result=view();
    check(result.has_value(),"Floor is visible");
    const auto& reflected=*result;
    near(reflected.eye,{0,-1.25F,5});
    near(transformPosition(reflected.mirror,{0,0,4}),{0,0,4});
    near(transformPosition(reflected.mirror,reflected.eye),camera);
    const Vector3 low{-.52F,3.08F,-1.42F}, high{.52F,3.92F,-.58F};
    check(!scene::boundsInsideFrustum(scene::extractFrustumPlanes(vp),low,high),"Source outside main frustum");
    check(reflected.accepts(low,high),"Source visible in mirror");
    check(!reflected.accepts({-1,-4,-2},{1,-1,-.5F}),"Wrong-side rejection");
    check(reflected.accepts({-.5F,-1,-2},{.5F,1,-1}),"Retain crossing objects");
    plane.width=.25F;
    check(!view()->accepts({2,3,-2},{3,4,-1}),"Finite aperture");
    plane.width=10;
    plane.maxDistance=2;
    check(!view()->accepts(low,high),"Range limit");
    plane.maxDistance=40;
    check(!PlanarReflectionView::make(plane,transform,{0,-1,5},vp),"One-sided mirror");
    transform=multiply(translation(-2,0,0),rotationY(1.57079633F));
    const auto side=view();
    check(side.has_value(),"Vertical plane");
    near(side->eye,{-4,1.25F,5});
    transform[0]=transform[1]=transform[2]=0;
    rejects(view);
    plane.width=std::numeric_limits<float>::infinity();
    rejects([&]{PlanarReflectionView::validate(plane);});
}

void registry() {
    const auto registry=makeRuntimeComponentRegistry();
    const auto name=scene::PlanarReflector::kTypeId;
    auto value=registry.defaults(name);
    auto components=[&] {return registry.projectRenderComponents(nlohmann::json{{name,value}});};
    scene::SceneDescription scene;
    scene.nodes.emplace_back().renderComponents=components();
    check(!PlanarReflectionView::select(scene),"Disabled discovery");
    value["data"]["enabled"]=true;
    scene.nodes.front().renderComponents=components();
    check(PlanarReflectionView::select(scene)==0,"Enabled discovery");
    PlanarSourceSelection selection;
    scene.nodes.front().id="floor";
    selection.reset(scene,0);
    check(selection.includes("moving"),"Unmarked reflection by default");
    value["data"]["markedOnly"]=true;
    scene.nodes.front().renderComponents=components();
    const auto id=azurerender::scene::PlanarSource::kTypeId;
    auto item=registry.defaults(id);
    auto& source=scene.nodes.emplace_back();
    source.id="moving";
    source.renderComponents=registry.projectRenderComponents(nlohmann::json{{id,item}});
    selection.reset(scene,0);
    check(selection.includes("moving") && !selection.includes("wall"),"Selective radiance");
    item["data"]["enabled"]=false;
    source.renderComponents=registry.projectRenderComponents(nlohmann::json{{id,item}});
    value["data"]["markedOnly"]=false;
    scene.nodes.front().renderComponents=components();
    selection.reset(scene,0);
    check(!selection.includes("moving") && selection.includes("wall"),"Depth-only override");
    selection.reset(scene,{});
    check(!selection.includes("wall"),"Cleared selection");
    scene.nodes.push_back(scene.nodes.front());
    rejects([&]{PlanarReflectionView::select(scene);});
    value["data"]["resolutionScale"]=2;
    rejects(components);
}
} // namespace

int main() {
    coverage();
    mirror();
    registry();
    std::cout<<"Planar reflection contracts passed\n";
}
