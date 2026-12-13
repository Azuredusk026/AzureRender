#include "animation/AnimationCurve.hpp"
#include "assets/GltfLoader.hpp"
#include <iostream>
#include <limits>
void check(bool b){if(!b)throw std::runtime_error("Curve contract failed");}
void checkPackedPose(){
    // Include a partial group beyond the library's 1024-joint job limit.
    LoadedAsset model;
    model.nodes.resize(1027);
    model.nodes.front().parent=1026;
    model.nodes.front().translation={1,0,0};
    model.nodes.back().scale={3,2,1};
    const auto base=bindAnimationPose(model);
    auto target=base;
    target.local.back().translation={8,0,0};
    target.local.back().rotation={0,0,0,-1};
    const auto result=blendAnimationPoses(model,base,target,.25F);
    check(result.local.back().translation[0]==2.F);
    check(result.nodeWorldMatrices.front()[12]==5.F);
    check(result.nodeWorldMatrices[1025][12]==0.F);
    check(std::abs(result.local.back().rotation[3]-1.F)<1e-6F);
    model.nodes.back().parent=0;
    bool rejected=false;
    try{(void)bindAnimationPose(model);}catch(const std::invalid_argument&){rejected=true;}
    check(rejected);
}
int main(){try{
    checkPackedPose();
    AnimationCurve c{{0,2},{0,0,2, 0,2,0},1,CurveInterpolation::CubicSpline,false};
    check(std::abs(sampleCurve(c,1)[0]-1.5F)<1e-6F);
    check(sampleCurve(c,-1)[0]==0&&sampleCurve(c,3)[0]==2);
    c.interpolation=CurveInterpolation::Step;c.values={0,2};check(sampleCurve(c,1)[0]==0&&sampleCurve(c,2)[0]==2);
    c.interpolation=CurveInterpolation::Linear;check(sampleCurve(c,1)[0]==1);
    c.times={0,0};bool rejected=false;try{sampleCurve(c,0);}catch(const std::exception&){rejected=true;}check(rejected);
    c.times={0,2};c.values[0]=std::numeric_limits<float>::quiet_NaN();rejected=false;try{sampleCurve(c,0);}catch(const std::exception&){rejected=true;}check(rejected);
    AnimationCurve q{{0,2},{0,0,0,1,0,0,0,-1},4,CurveInterpolation::Linear,true};
    check(std::abs(sampleCurve(q,1)[3]-1)<1e-6F);
    // Near-coincident keys must still advance, including on the opposite hemisphere.
    auto small=q;
    small.values={0,0,0,1, 0,0,-std::sin(.01F),-std::cos(.01F)};
    check(std::abs(sampleCurve(small,1)[2]-std::sin(.005F))<1e-6F);
    q.interpolation=CurveInterpolation::CubicSpline;
    q.values={0,0,0,0, 0,0,0,1, 0,0,0,0, 0,0,0,0, 0,0,1,0, 0,0,0,0};
    auto midpoint=sampleCurve(q,1);check(std::abs(midpoint[2]-.70710678F)<1e-6F&&std::abs(midpoint[3]-.70710678F)<1e-6F);

    for(const auto& curve : {AnimationCurve{{0,2},{1,3},1,CurveInterpolation::Step,false},
                            AnimationCurve{{0,2},{1,3},1,CurveInterpolation::Linear,false},q}){
        PreparedAnimationCurve prepared(curve);
        for(float t : {-1.F,0.F,.25F,1.F,2.F,3.F})check(prepared.sample(t)==sampleCurve(curve,t));
        bool invalidTime=false;try{prepared.sample(std::numeric_limits<float>::infinity());}catch(const std::invalid_argument&){invalidTime=true;}check(invalidTime);
    }
    AnimationCurve editable{{0,2},{1,3},1};PreparedAnimationCurve frozen(editable);
    editable.values[0]=std::numeric_limits<float>::quiet_NaN();
    check(frozen.sample(1)[0]==2);bool rawRejected=false;
    try{sampleCurve(editable,1);}catch(const std::invalid_argument&){rawRejected=true;}check(rawRejected);
    bool prepareRejected=false;try{PreparedAnimationCurve invalid(editable);}catch(const std::invalid_argument&){prepareRejected=true;}check(prepareRejected);
    std::cout<<"Curve interpolation, time scaling, quaternion and invalid inputs passed\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
