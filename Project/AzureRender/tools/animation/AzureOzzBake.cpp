#include "assets/GltfLoader.hpp"
#include <ozz/animation/offline/animation_builder.h>
#include <ozz/animation/offline/raw_animation.h>
#include <ozz/animation/offline/raw_skeleton.h>
#include <ozz/animation/offline/raw_track.h>
#include <ozz/animation/offline/skeleton_builder.h>
#include <ozz/animation/offline/track_builder.h>
#include <ozz/animation/offline/track_optimizer.h>
#include <ozz/animation/runtime/animation.h>
#include <ozz/animation/runtime/local_to_model_job.h>
#include <ozz/animation/runtime/sampling_job.h>
#include <ozz/animation/runtime/skeleton.h>
#include <ozz/animation/runtime/track.h>
#include <ozz/animation/runtime/track_sampling_job.h>
#include <ozz/base/io/archive.h>
#include <ozz/base/io/stream.h>
#include <ozz/base/maths/soa_transform.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>

namespace azure_ozz_bake {
struct TrackHeader {
    std::uint32_t clip = 0;
    float duration = 0;

    void Save(ozz::io::OArchive& archive) const {
        archive << clip;
        archive << duration;
    }

    void Load(ozz::io::IArchive& archive, std::uint32_t version) {
        if (version != 1) throw std::runtime_error("Unsupported Azure ozz track archive version");
        archive >> clip;
        archive >> duration;
    }
};
}

namespace ozz::io {
OZZ_IO_TYPE_VERSION(1, azure_ozz_bake::TrackHeader)
OZZ_IO_TYPE_TAG("azure-ozz-tracks", azure_ozz_bake::TrackHeader)
}

namespace {
using azure_ozz_bake::TrackHeader;
using namespace ozz::animation;
using namespace ozz::animation::offline;
using namespace ozz::math;
constexpr float kMatrixErrorLimit = 1.e-5F;
constexpr float kTrackReductionTolerance = 1.e-6F;
constexpr std::size_t kTrackKeyBudget = 1000000; // Joint times, with three channels each.
constexpr std::size_t kTrackArchiveBudget = 64u * 1024u * 1024u;
constexpr unsigned kVerificationDivisions = 16;
constexpr unsigned kChecksPerBakedSegment = 4;
constexpr unsigned kOffGridSamples = 211;
constexpr std::size_t kVerificationBudget = 4000000;

struct MatrixError {
    float magnitude = 0;
    float time = 0;
    std::size_t sourceNode = 0;
    int column = 0;
    int row = 0;
    float source = 0;
    float compressed = 0;

    void compare(float expected,float actual,float at,std::size_t node,int c,int r) {
        const float error=std::abs(actual-expected);
        if(!std::isfinite(error))throw std::runtime_error("Non-finite ozz model transform");
        if(error>magnitude)*this={error,at,node,c,r,expected,actual};
    }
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

auto buildSkeleton(const LoadedAsset& asset,std::vector<std::size_t>& order) {
    if(asset.nodes.empty()||asset.nodes.size()>Skeleton::kMaxJoints)
        throw std::invalid_argument("Invalid ozz skeleton size");
    RawSkeleton hierarchy;
    joints(asset,-1,hierarchy.roots,order);
    if(order.size()!=asset.nodes.size())throw std::invalid_argument("Disconnected hierarchy");
    auto skeleton=SkeletonBuilder{}(hierarchy);
    if(!skeleton)throw std::runtime_error("SkeletonBuilder failed");
    return skeleton;
}

void finishArchive(ozz::io::MemoryStream& stream,const char* output,bool verify=false) {
    std::vector<char> bytes(stream.Size());
    if(stream.Seek(0,ozz::io::Stream::kSet)||stream.Read(bytes.data(),bytes.size())!=bytes.size())
        throw std::runtime_error("Archive verification failed");
    if (verify) {
        // Compare an external file to the validated archive before trusting its contents.
        std::ifstream file(std::filesystem::u8path(output),std::ios::binary|std::ios::ate);
        if (!file || file.tellg()!=static_cast<std::streamoff>(bytes.size()))
            throw std::runtime_error("Track archive differs from the verified source archive");
        file.seekg(0);
        for (std::size_t offset=0;offset<bytes.size();) {
            std::array<char,4096> buffer;
            const auto count=std::min(buffer.size(),bytes.size()-offset);
            if (!file.read(buffer.data(),static_cast<std::streamsize>(count)) ||
                !std::equal(buffer.data(),buffer.data()+count,bytes.data()+offset))
                throw std::runtime_error("Track archive differs from the verified source archive");
            offset+=count;
        }
        return;
    }
    auto* file=std::fopen(output,"wbx");
    if(!file)throw std::runtime_error("Output must be a new writable file");
    const auto written=std::fwrite(bytes.data(),1,bytes.size(),file);
    if(std::fclose(file)||written!=bytes.size())throw std::runtime_error("Archive write failed");
}

void writeSkeleton(const Skeleton& skeleton,const char* output) {
    ozz::io::MemoryStream stream;
    ozz::io::OArchive archive(&stream);
    archive<<skeleton;
    finishArchive(stream,output);
}

std::vector<float> clipTimes(const AssetAnimation& clip,std::size_t joints) {
    const float duration=clip.endTime-clip.startTime;
    if(!(duration>0) || !std::isfinite(duration))throw std::invalid_argument("Invalid animation interval");
    std::set<float> times{0,duration};
    for(const auto& channel:clip.channels){
        if(channel.path==AssetAnimationPath::Weights||channel.path==AssetAnimationPath::Opacity)continue;
        const auto& curve=clip.samplers.at(channel.samplerIndex).curve;
        if(curve.interpolation!=CurveInterpolation::Linear)
            throw std::invalid_argument("Skeletal STEP and CUBICSPLINE need lossless import");
        for(float t:curve.times) {
            const float relative=t-clip.startTime;
            if (!std::isfinite(relative) || relative<0 || relative>duration)
                throw std::invalid_argument("Invalid skeletal key time");
            times.insert(relative);
            if(times.size()>65535 || joints*times.size()>4000000)
                throw std::invalid_argument("Clip exceeds the bake key budget");
        }
    }
    return {times.begin(),times.end()};
}

template<class Sample>
void visitTimes(const std::vector<float>& times,unsigned divisions,const Sample& sample) {
    sample(times.front());
    for (std::size_t i=1;i<times.size();++i) {
        const float previous=times[i-1];
        for(unsigned part=1;part<divisions;++part)
            sample(previous+(times[i]-previous)*(static_cast<float>(part)/divisions));
        sample(times[i]);
    }
}

RawAnimation rawClip(const LoadedAsset& asset,const PreparedAssetAnimations& prepared,
                     std::size_t clipIndex,const std::vector<std::size_t>& order,
                     const std::vector<float>& times,unsigned divisions=1) {
    RawAnimation raw;
    raw.name=asset.animations.at(clipIndex).name.c_str();
    raw.duration=times.back();
    raw.tracks.resize(order.size());
    float lastRatio=-1.F;
    visitTimes(times,divisions,[&](float time) {
        const float ratio=time/raw.duration;
        // Subdivision may encounter no representable ratio between adjacent keys.
        if (divisions>1 && ratio<=lastRatio) return;
        lastRatio=ratio;
        const auto pose=sampleLocalAnimationPose(asset,clipIndex,time,false,&prepared);
        for(std::size_t i=0;i<order.size();++i){
            const auto n=transform(pose.local.at(order[i]));
            auto& track=raw.tracks[i];
            track.translations.push_back({time,n.translation});
            track.rotations.push_back({time,n.rotation});
            track.scales.push_back({time,n.scale});
        }
    });
    return raw;
}

template<class Sample>
MatrixError verifyMatrices(const LoadedAsset& asset,const PreparedAssetAnimations& prepared,
                           std::size_t clipIndex,const std::vector<std::size_t>& order,
                           const Skeleton& skeleton,std::vector<SoaTransform>& locals,
                           const std::vector<float>& times,unsigned divisions,
                           unsigned offGridSamples,const Sample& sample) {
    std::vector<Float4x4> models(order.size());
    LocalToModelJob model;
    model.skeleton=&skeleton;
    model.input=ozz::make_span(locals);
    model.output=ozz::make_span(models);
    MatrixError worst;
    const auto compare=[&](float time) {
        sample(time/times.back());
        if(!model.Run())throw std::runtime_error("ozz model-space job failed");
        const auto reference=sampleAnimationPose(asset,clipIndex,time,false,&prepared);
        for(std::size_t i=0;i<order.size();++i){
            const auto& expected=reference.nodeWorldMatrices.at(order[i]);
            for(int c=0;c<4;++c){
                float actual[4];
                StorePtrU(models[i].cols[c],actual);
                for(int k=0;k<4;++k){
                    worst.compare(expected[c*4+k],actual[k],time,order[i],c,k);
                }
            }
        }
    };
    visitTimes(times,divisions,compare);
    for(unsigned i=0;i<offGridSamples;++i)
        compare((static_cast<float>(i)+.371F)*times.back()/offGridSamples);
    return worst;
}

void logResult(const char* format,std::size_t clipIndex,std::size_t joints,std::size_t keys,
               unsigned subdivisions,std::size_t bytes,std::size_t samples,const MatrixError& worst) {
    std::cout<<std::setprecision(std::numeric_limits<float>::max_digits10)
             <<"clip="<<clipIndex<<" joints="<<joints<<" keys="<<keys
             <<" maxMatrixError="<<worst.magnitude<<" matrixErrorLimit="<<kMatrixErrorLimit
             <<" sampleTime="<<worst.time<<" sourceNode="<<worst.sourceNode
             <<" column="<<worst.column<<" row="<<worst.row
             <<" sourceValue="<<worst.source<<" compressedValue="<<worst.compressed
             <<" format="<<format<<" subdivisions="<<subdivisions<<" archiveBytes="<<bytes
             <<" verificationSamples="<<samples<<'\n';
}

template<class Object>
void readTagged(ozz::io::IArchive& archive,Object& object) {
    if (!archive.TestTag<Object>()) throw std::runtime_error("Unexpected ozz archive object");
    archive >> object;
}

void bake(const LoadedAsset& asset,std::size_t clipIndex,const char* output) {
    std::vector<std::size_t> order;
    const auto skeleton=buildSkeleton(asset,order);
    const auto times=clipTimes(asset.animations.at(clipIndex),order.size());
    const PreparedAssetAnimations prepared(asset);
    const auto raw=rawClip(asset,prepared,clipIndex,order,times);
    auto animation=AnimationBuilder{}(raw);
    if(!animation)throw std::runtime_error("AnimationBuilder failed");
    ozz::io::MemoryStream stream;
    ozz::io::OArchive archive(&stream);
    archive << *skeleton;
    archive << *animation;
    if(stream.Seek(0,ozz::io::Stream::kSet))throw std::runtime_error("Archive seek failed");
    ozz::io::IArchive reader(&stream);
    Skeleton rig;
    Animation decoded;
    readTagged(reader,rig);
    readTagged(reader,decoded);
    SamplingJob::Context context(rig.num_joints());
    std::vector<SoaTransform> locals(rig.num_soa_joints());
    SamplingJob sample;
    sample.animation=&decoded;
    sample.context=&context;
    sample.output=ozz::make_span(locals);
    const auto worst=verifyMatrices(asset,prepared,clipIndex,order,rig,locals,times,4,0,[&](float ratio) {
        sample.ratio=ratio;
        if(!sample.Run())throw std::runtime_error("ozz animation sampling failed");
    });
    logResult("animation",clipIndex,order.size(),times.size(),1,stream.Size(),1+(times.size()-1)*4,worst);
    if(worst.magnitude>kMatrixErrorLimit)throw std::runtime_error("Compression exceeds model-space tolerance");
    finishArchive(stream,output);
}

struct JointTracks {
    Float3Track translation;
    QuaternionTrack rotation;
    Float3Track scale;
};

template<class Raw,class Keys>
auto buildTrack(const Keys& keys,float duration,bool reduce) {
    Raw raw;
    for(const auto& key:keys) {
        const float ratio=key.time/duration;
        if(raw.keyframes.empty() || ratio>raw.keyframes.back().ratio)
            raw.keyframes.push_back({RawTrackInterpolation::kLinear,ratio,key.value});
    }
    Raw reduced;
    if (reduce) {
        TrackOptimizer optimizer;
        optimizer.tolerance=kTrackReductionTolerance;
        if (!optimizer(raw,&reduced)) throw std::runtime_error("TrackOptimizer failed");
    }
    auto track=TrackBuilder{}(reduce?reduced:raw);
    if (!track) throw std::runtime_error("TrackBuilder failed");
    return track;
}

template<class Job,class Track,class Value>
void sampleTrack(const Track& track,float ratio,Value& value) {
    Job job;
    job.track=&track;
    job.ratio=ratio;
    job.result=&value;
    if (!job.Run()) throw std::runtime_error("ozz track sampling failed");
}

void sampleTracks(const std::vector<JointTracks>& tracks,float ratio,std::vector<SoaTransform>& locals) {
    for(std::size_t group=0;group<locals.size();++group) {
        SimdFloat4 translations[4],rotations[4],scales[4];
        for(std::size_t lane=0;lane<4;++lane) {
            Float3 translation=Float3::zero(),scale=Float3::one();
            Quaternion rotation=Quaternion::identity();
            const auto joint=group*4+lane;
            if(joint<tracks.size()) {
                sampleTrack<Float3TrackSamplingJob>(tracks[joint].translation,ratio,translation);
                sampleTrack<QuaternionTrackSamplingJob>(tracks[joint].rotation,ratio,rotation);
                sampleTrack<Float3TrackSamplingJob>(tracks[joint].scale,ratio,scale);
            }
            translations[lane]=simd_float4::Load3PtrU(&translation.x);
            rotations[lane]=NormalizeSafe4(simd_float4::LoadPtrU(&rotation.x),simd_float4::w_axis());
            scales[lane]=simd_float4::Load3PtrU(&scale.x);
        }
        Transpose4x3(translations,&locals[group].translation.x);
        Transpose4x4(rotations,&locals[group].rotation.x);
        Transpose4x3(scales,&locals[group].scale.x);
    }
}

std::size_t writeTracks(const RawAnimation& raw,const TrackHeader& header,const Skeleton& skeleton,
                        ozz::io::MemoryStream& stream) {
    ozz::io::OArchive archive(&stream);
    archive << header;
    archive << skeleton;
    std::size_t keys=0;
    for (const auto& joint:raw.tracks) {
        const auto translation=buildTrack<RawFloat3Track>(joint.translations,raw.duration,true);
        const auto& first=joint.rotations.front().value;
        // Quaternion reduction uses half-angle cosine distance, not model-space error.
        const bool constantRotation=std::all_of(joint.rotations.begin(),joint.rotations.end(),[&](const auto& key) {
            const auto& q=key.value;
            return (q.x==first.x && q.y==first.y && q.z==first.z && q.w==first.w) ||
                   (q.x==-first.x && q.y==-first.y && q.z==-first.z && q.w==-first.w);
        });
        const auto rotation=buildTrack<RawQuaternionTrack>(joint.rotations,raw.duration,constantRotation);
        const auto scale=buildTrack<RawFloat3Track>(joint.scales,raw.duration,true);
        keys+=translation->ratios().size()+rotation->ratios().size()+scale->ratios().size();
        archive << *translation;
        archive << *rotation;
        archive << *scale;
    }
    return keys;
}

void bakeTracks(const LoadedAsset& asset,std::uint32_t clipIndex,const char* output,bool verify) {
    std::vector<std::size_t> order;
    const auto skeleton=buildSkeleton(asset,order);
    const auto times=clipTimes(asset.animations.at(clipIndex),order.size());
    const PreparedAssetAnimations prepared(asset);
    const TrackHeader header{clipIndex,times.back()};
    const auto verificationSamples=1+(times.size()-1)*kVerificationDivisions+kOffGridSamples;
    if(verificationSamples*order.size()>kVerificationBudget)
        throw std::invalid_argument("Clip exceeds the track verification budget");
    MatrixError best;
    best.magnitude=std::numeric_limits<float>::infinity();
    std::size_t bestKeys=0,bestBytes=0,bestSamples=0;
    unsigned bestSubdivisions=0;
    for(unsigned subdivisions:{1u,4u,16u,32u,64u}) {
        const auto sampleCount=1+(times.size()-1)*subdivisions;
        const auto divisions=std::max(kVerificationDivisions,subdivisions*kChecksPerBakedSegment);
        const auto tested=1+(times.size()-1)*divisions+kOffGridSamples;
        if (sampleCount*order.size()>kTrackKeyBudget || tested*order.size()>kVerificationBudget) break;
        ozz::io::MemoryStream stream;
        const auto keys=writeTracks(rawClip(asset,prepared,clipIndex,order,times,subdivisions),header,*skeleton,stream);
        const auto bytes=stream.Size();
        if (bytes>kTrackArchiveBudget) break;
        if (stream.Seek(0,ozz::io::Stream::kSet)) throw std::runtime_error("Archive seek failed");
        ozz::io::IArchive archive(&stream);
        TrackHeader decoded;
        Skeleton rig;
        readTagged(archive,decoded);
        readTagged(archive,rig);
        if(decoded.clip!=clipIndex || decoded.duration!=header.duration ||
           rig.num_joints()!=skeleton->num_joints())
            throw std::runtime_error("Track archive metadata failed round-trip");
        std::vector<JointTracks> tracks(order.size());
        for (auto& joint:tracks) {
            readTagged(archive,joint.translation);
            readTagged(archive,joint.rotation);
            readTagged(archive,joint.scale);
        }
        if (static_cast<std::size_t>(stream.Tell())!=bytes)
            throw std::runtime_error("Unexpected data at end of ozz track archive");
        std::vector<SoaTransform> locals(rig.num_soa_joints());
        const auto worst=verifyMatrices(asset,prepared,clipIndex,order,rig,locals,times,
            divisions,kOffGridSamples,[&](float ratio) { sampleTracks(tracks,ratio,locals); });
        if (worst.magnitude<=kMatrixErrorLimit) {
            finishArchive(stream,output,verify);
            logResult("azure-ozz-tracks-v1",clipIndex,order.size(),keys,subdivisions,bytes,tested,worst);
            return;
        }
        if (worst.magnitude<best.magnitude) {
            best=worst;
            bestKeys=keys;
            bestBytes=bytes;
            bestSamples=tested;
            bestSubdivisions=subdivisions;
        }
    }
    if (!bestSubdivisions) throw std::invalid_argument("Clip exceeds the track bake budget");
    logResult("azure-ozz-tracks-v1",clipIndex,order.size(),bestKeys,bestSubdivisions,bestBytes,bestSamples,best);
    throw std::runtime_error("Native tracks exceed model-space tolerance within the bake budget");
}

void compareSkeleton(const LoadedAsset& source,const LoadedAsset& prepared) {
    if(source.ozzSkeleton || !prepared.ozzSkeleton || source.nodes.size()!=prepared.nodes.size() ||
       source.animations.size()!=prepared.animations.size())
        throw std::invalid_argument("Expected the source and prepared copy of one glTF model");
    MatrixError worst;
    const auto compare=[&](const AssetPose& a,const AssetPose& b,float time) {
        for(std::size_t j=0;j<a.nodeWorldMatrices.size();++j)
            for(int k=0;k<16;++k)worst.compare(a.nodeWorldMatrices[j][k],
                b.nodeWorldMatrices.at(j)[k],time,j,k/4,k%4);
    };
    compare(bindAnimationPose(source),bindAnimationPose(prepared),0.F);
    const PreparedAssetAnimations a(source),b(prepared);
    for(std::size_t clip=0;clip<source.animations.size();++clip) {
        const auto& c=source.animations[clip];
        std::set<float> times{0,c.endTime-c.startTime};
        for(const auto& sampler:c.samplers)
            for(float t:sampler.curve.times)times.insert(t-c.startTime);
        const auto evaluate=[&](float time) {
            compare(sampleAnimationPose(source,clip,time,false,&a),
                    sampleAnimationPose(prepared,clip,time,false,&b),time);
        };
        float previous=0;
        for(float time:times){
            if(time>previous)for(int i=1;i<4;++i)evaluate(previous+(time-previous)*(.25F*i));
            evaluate(time);
            previous=time;
        }
    }
    std::cout<<std::setprecision(std::numeric_limits<float>::max_digits10)
             <<"skeletonMaxMatrixError="<<worst.magnitude<<" matrixErrorLimit="<<kMatrixErrorLimit
             <<" sampleTime="<<worst.time<<" sourceNode="<<worst.sourceNode
             <<" column="<<worst.column<<" row="<<worst.row<<'\n';
    if(worst.magnitude>kMatrixErrorLimit)throw std::runtime_error("Prepared skeleton exceeds model-space tolerance");
}

std::uint32_t readClipIndex(std::string_view index) {
    if(index.empty()||index.find_first_not_of("0123456789")!=std::string_view::npos)
        throw std::invalid_argument("Invalid clip index");
    const auto value=std::stoull(std::string(index));
    if(value>std::numeric_limits<std::uint32_t>::max())
        throw std::invalid_argument("Clip index exceeds the archive field");
    return static_cast<std::uint32_t>(value);
}
}

int main(int argc,char** argv) {
    try{
        if(argc==5) {
            const std::string_view mode=argv[1];
            if(mode=="--tracks" || mode=="--verify-tracks") {
                bakeTracks(loadGltfAsset(argv[2]),readClipIndex(argv[3]),argv[4],mode=="--verify-tracks");
                return 0;
            }
        }
        if(argc!=4)throw std::invalid_argument(
            "AzureOzzBake source.glb clip_index new_output.ozztracks\n"
            "AzureOzzBake --verify-skeleton source.glb prepared.glb\n"
            "AzureOzzBake source.glb --skeleton-only new_output.ozz\n"
            "AzureOzzBake --verify-tracks source.glb clip_index file.ozztracks\n"
            "AzureOzzBake source.glb clip_index new_output.ozz (legacy Animation)");
        const std::string index=argv[2];
        if(std::string_view(argv[1])=="--verify-skeleton"){
            compareSkeleton(loadGltfAsset(argv[2]),loadGltfAsset(argv[3]));
            return 0;
        }
        if(index=="--skeleton-only"){
            std::vector<std::size_t> order;
            const auto skeleton=buildSkeleton(loadGltfAsset(argv[1]),order);
            writeSkeleton(*skeleton,argv[3]);
            return 0;
        }
        const auto format=std::filesystem::u8path(argv[3]).extension();
        const auto clip=readClipIndex(index);
        if(format==".ozztracks") {
            bakeTracks(loadGltfAsset(argv[1]),clip,argv[3],false);
        } else if(format==".ozz") {
            bake(loadGltfAsset(argv[1]),clip,argv[3]);
        } else {
            throw std::invalid_argument("Use .ozztracks for a clip, or .ozz for legacy Animation");
        }
        return 0;
    }catch(const std::exception& e){
        std::cerr<<e.what()<<'\n';
        return 1;
    }
}
