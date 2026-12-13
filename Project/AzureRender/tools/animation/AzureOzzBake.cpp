#include "assets/GltfLoader.hpp"
#include <ozz/animation/offline/animation_builder.h>
#include <ozz/animation/offline/raw_animation.h>
#include <ozz/animation/offline/raw_skeleton.h>
#include <ozz/animation/offline/skeleton_builder.h>
#include <ozz/animation/runtime/animation.h>
#include <ozz/animation/runtime/local_to_model_job.h>
#include <ozz/animation/runtime/sampling_job.h>
#include <ozz/animation/runtime/skeleton.h>
#include <ozz/base/io/archive.h>
#include <ozz/base/io/stream.h>
#include <ozz/base/maths/soa_transform.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iomanip>
#include <iostream>
#include <limits>
#include <set>
#include <stdexcept>

namespace {
using namespace ozz::animation;
using namespace ozz::animation::offline;
using namespace ozz::math;
constexpr float kMatrixErrorLimit = 1.e-5F;

struct MatrixError {
    float magnitude = 0;
    float time = 0;
    std::size_t sourceNode = 0;
    int column = 0;
    int row = 0;
    float source = 0;
    float compressed = 0;
};

template<class Node>
Transform transform(const Node& n) {
    const auto& t=n.translation;
    const auto& q=n.rotation;
    const auto& s=n.scale;
    return {Float3(t[0],t[1],t[2]),Normalize(Quaternion(q[0],q[1],q[2],q[3])),Float3(s[0],s[1],s[2])};
}

// SkeletonBuilder assigns indices in depth-first order, independently of glTF's
// node or skin arrays. Record the original index in each unique joint name.
void joints(const LoadedAsset& asset,int parent,RawSkeleton::Joint::Children& children,
            std::vector<std::size_t>& order) {
    for(std::size_t i=0;i<asset.nodes.size();++i){
        const auto& node=asset.nodes[i];
        if(node.parent!=parent)continue;
        if(node.usesMatrix)throw std::invalid_argument("Matrix node requires explicit TRS conversion");
        order.push_back(i);
        auto& joint=children.emplace_back();
        joint.name=(std::to_string(i)+"/"+node.name).c_str();
        joint.transform=transform(node);
        joints(asset,static_cast<int>(i),joint.children,order);
    }
}

void bake(const LoadedAsset& asset,std::size_t clipIndex,const char* output) {
    const auto& clip=asset.animations.at(clipIndex);
    if(asset.nodes.empty()||asset.nodes.size()>Skeleton::kMaxJoints)
        throw std::invalid_argument("Invalid ozz skeleton size");
    RawSkeleton hierarchy;
    std::vector<std::size_t> order;
    joints(asset,-1,hierarchy.roots,order);
    if(order.size()!=asset.nodes.size())throw std::invalid_argument("Disconnected hierarchy");
    auto skeleton=SkeletonBuilder{}(hierarchy);
    if(!skeleton)throw std::runtime_error("SkeletonBuilder failed");
    RawAnimation raw;
    raw.name=clip.name.c_str();
    raw.duration=clip.endTime-clip.startTime;
    if(!(raw.duration>0))throw std::invalid_argument("Empty animation interval");
    raw.tracks.resize(order.size());
    std::set<float> times{0,raw.duration};
    for(const auto& channel:clip.channels){
        if(channel.path==AssetAnimationPath::Weights||channel.path==AssetAnimationPath::Opacity)continue;
        const auto& curve=clip.samplers.at(channel.samplerIndex).curve;
        if(curve.interpolation!=CurveInterpolation::Linear)
            throw std::invalid_argument("Skeletal STEP and CUBICSPLINE need lossless import");
        for(float t:curve.times)times.insert(t-clip.startTime);
    }
    if(times.size()>65535 || order.size()*times.size()>4000000)
        throw std::invalid_argument("Clip exceeds the bake key budget");
    const PreparedAssetAnimations prepared(asset);
    for(float t:times){
        const auto pose=sampleAnimationPose(asset,clipIndex,t,false,&prepared);
        for(std::size_t i=0;i<order.size();++i){
            const auto n=transform(pose.local.at(order[i]));
            auto& track=raw.tracks[i];
            track.translations.push_back({t,n.translation});
            track.rotations.push_back({t,n.rotation});
            track.scales.push_back({t,n.scale});
        }
    }
    auto animation=AnimationBuilder{}(raw);
    if(!animation)throw std::runtime_error("AnimationBuilder failed");
    SamplingJob::Context context(skeleton->num_joints());
    std::vector<SoaTransform> locals(skeleton->num_soa_joints());
    std::vector<Float4x4> models(order.size());
    SamplingJob sample;
    sample.animation=animation.get();
    sample.context=&context;
    sample.output=ozz::make_span(locals);
    LocalToModelJob model;
    model.skeleton=skeleton.get();
    model.input=ozz::make_span(locals);
    model.output=ozz::make_span(models);
    MatrixError worst;
    const auto compare=[&](float time) {
        sample.ratio=time/raw.duration;
        if(!sample.Run()||!model.Run())throw std::runtime_error("ozz pose job failed");
        const auto reference=sampleAnimationPose(asset,clipIndex,time,false,&prepared);
        for(std::size_t i=0;i<order.size();++i){
            const auto& expected=reference.nodeWorldMatrices.at(order[i]);
            for(int c=0;c<4;++c){
                float actual[4];
                StorePtrU(models[i].cols[c],actual);
                for(int k=0;k<4;++k){
                    const float source=expected[c*4+k];
                    const float error=std::abs(actual[k]-source);
                    if(!std::isfinite(error))throw std::runtime_error("Non-finite ozz model transform");
                    if(error>worst.magnitude) worst={error,time,order[i],c,k,source,actual[k]};
                }
            }
        }
    };
    float previous=0;
    for(float time:times){
        if(time>previous)for(int i=1;i<4;++i)compare(previous+(time-previous)*(.25F*i));
        compare(time);
        previous=time;
    }
    std::cout<<std::setprecision(std::numeric_limits<float>::max_digits10)
             <<"clip="<<clipIndex<<" joints="<<order.size()<<" keys="<<times.size()
             <<" maxMatrixError="<<worst.magnitude<<" matrixErrorLimit="<<kMatrixErrorLimit
             <<" sampleTime="<<worst.time<<" sourceNode="<<worst.sourceNode
             <<" column="<<worst.column<<" row="<<worst.row
             <<" sourceValue="<<worst.source<<" compressedValue="<<worst.compressed<<'\n';
    if(worst.magnitude>kMatrixErrorLimit)throw std::runtime_error("Compression exceeds model-space tolerance");
    ozz::io::MemoryStream stream;
    ozz::io::OArchive archive(&stream);
    archive<<*skeleton;
    archive<<*animation;
    std::vector<char> bytes(stream.Size());
    if(stream.Seek(0,ozz::io::Stream::kSet)||stream.Read(bytes.data(),bytes.size())!=bytes.size())
        throw std::runtime_error("Archive verification failed");
    // Exclusive creation preserves existing source and previous outputs.
    auto* file=std::fopen(output,"wbx");
    if(!file)throw std::runtime_error("Output must be a new writable file");
    const auto written=std::fwrite(bytes.data(),1,bytes.size(),file);
    if(std::fclose(file)||written!=bytes.size())throw std::runtime_error("Archive write failed");
}
}

int main(int argc,char** argv) {
    try{
        if(argc!=4)throw std::invalid_argument("AzureOzzBake source.glb clip_index new_output.ozz");
        const std::string index=argv[2];
        if(index.empty()||index.find_first_not_of("0123456789")!=std::string::npos)
            throw std::invalid_argument("Invalid clip index");
        bake(loadGltfAsset(argv[1]),std::stoul(index),argv[3]);
        return 0;
    }catch(const std::exception& e){
        std::cerr<<e.what()<<'\n';
        return 1;
    }
}
