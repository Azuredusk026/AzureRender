#include "animation/LayerPathCache.hpp"
#include "animation/QuaternionMath.hpp"
#include "assets/GltfLoader.hpp"

#include <ozz/animation/runtime/blending_job.h>
#include <ozz/animation/runtime/skeleton.h>
#include <ozz/base/maths/quaternion.h>
#include <ozz/base/maths/soa_transform.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>

AssetPose sampleLocalAnimationPose(const LoadedAsset&, std::size_t, float, bool, const PreparedAssetAnimations*);

std::vector<float> PreparedAnimationCurve::interpolate(const AnimationCurve& curve,float time) {
    if(!std::isfinite(time))throw std::invalid_argument("Animation sample time must be finite");
    const std::size_t stride=curve.interpolation==CurveInterpolation::CubicSpline?3:1;
    auto upper=std::upper_bound(curve.times.begin(),curve.times.end(),time);
    std::size_t end=static_cast<std::size_t>(upper-curve.times.begin());
    end=std::min(end,curve.times.size()-1);const auto start=end?end-1:0;
    const float dt=curve.times[end]-curve.times[start];
    const float t=dt>0?std::clamp((time-curve.times[start])/dt,0.0F,1.0F):0;
    const auto key=[&](std::size_t k,std::size_t component,std::size_t part){return curve.values[(k*stride+part)*curve.width+component];};
    std::vector<float> out(curve.width);
    const auto valuePart=stride==3?1U:0U;
    if(time<=curve.times.front()||time>=curve.times.back()||curve.interpolation==CurveInterpolation::Step){
        const auto k=time<=curve.times.front()?0:time>=curve.times.back()?curve.times.size()-1:start;
        for(std::size_t i=0;i<out.size();++i)out[i]=key(k,i,valuePart);
    }else if(stride==3){
        const float t2=t*t,t3=t2*t;
        for(std::size_t i=0;i<out.size();++i)out[i]=(2*t3-3*t2+1)*key(start,i,1)+(t3-2*t2+t)*dt*key(start,i,2)
            +(-2*t3+3*t2)*key(end,i,1)+(t3-t2)*dt*key(end,i,0);
    }else if(curve.rotation){
        using namespace ozz::math;
        const auto quat=[&](std::size_t k){return Normalize(Quaternion(key(k,0,0),key(k,1,0),key(k,2,0),key(k,3,0)));};
        const auto a=quat(start);
        auto b=quat(end);
        if(Dot(a,b)<0)b=-b;
        // ozz SLerp returns its first input for near-identical keys.
        const auto q=Dot(a,b)>=.999F ? NLerp(a,b,t) : SLerp(a,b,t);
        return {q.x,q.y,q.z,q.w};
    }else{
        for(std::size_t i=0;i<out.size();++i)out[i]=(1-t)*key(start,i,0)+t*key(end,i,0);
    }
    if(curve.rotation){
        using namespace ozz::math;
        const Quaternion q(out[0],out[1],out[2],out[3]);
        if(Dot(q,q)<1e-16F)throw std::invalid_argument("Interpolated quaternion has zero length");
        const auto n=Normalize(q);
        return {n.x,n.y,n.z,n.w};
    }
    return out;
}

namespace {
using namespace ozz::math;
using Job=ozz::animation::BlendingJob;
using SoaPose=std::vector<SoaTransform>;

// ozz-animation 0.17.0, samples/{blend,partial_blend}. Keep glTF node order,
// including unskinned transform parents, and pad the last SIMD group.
SoaPose pack(const AssetPose& pose) {
    SoaPose data((pose.local.size()+3)/4);
    for(std::size_t i=0;i<data.size();++i){
        SimdFloat4 t[4],r[4],s[4];
        for(std::size_t k=0;k<4;++k){
            const auto node=i*4+k<pose.local.size()?pose.local[i*4+k]:AssetNodePose{};
            t[k]=simd_float4::Load3PtrU(node.translation.data());
            r[k]=simd_float4::LoadPtrU(node.rotation.data());
            s[k]=simd_float4::Load3PtrU(node.scale.data());
        }
        Transpose4x3(t,&data[i].translation.x);
        Transpose4x4(r,&data[i].rotation.x);
        Transpose4x3(s,&data[i].scale.x);
    }
    return data;
}

void blend(AssetPose& pose, const SoaPose& rest, std::vector<Job::Layer>& layers,
           bool additive=false,const std::vector<SimdFloat4>* mask=nullptr){
    using Skeleton=ozz::animation::Skeleton;
    SoaPose output(rest.size());
    // Node arrays can include meshes outside the rig. A job has a bounded
    // weight scratch buffer, so split large arrays at aligned group boundaries.
    for(std::size_t begin=0;begin<rest.size();){
        const auto count=std::min<std::size_t>(Skeleton::kMaxSoAJoints,rest.size()-begin);
        Job job;
        job.rest_pose={rest.data()+begin,count};
        job.output={output.data()+begin,count};
        if(mask)job.threshold=1.F;
        if(additive)job.additive_layers=ozz::make_span(layers);
        else job.layers=ozz::make_span(layers);
        if(!job.Run())throw std::runtime_error("Invalid ozz pose blend");
        begin+=count;
        for(auto& layer:layers){
            layer.transform=layer.transform.subspan(count,rest.size()-begin);
            if(mask)layer.joint_weights=layer.joint_weights.subspan(count,rest.size()-begin);
        }
    }
    for(std::size_t i=0;i<output.size();++i){
        SimdFloat4 t[4],r[4],s[4];
        Transpose3x4(&output[i].translation.x,t);
        Transpose4x4(&output[i].rotation.x,r);
        Transpose3x4(&output[i].scale.x,s);
        for(std::size_t k=0;k<4 && i*4+k<pose.local.size();++k){
            if(mask && !(MoveMask(CmpGt((*mask)[i],simd_float4::zero())) & (1<<k)))continue;
            auto& node=pose.local[i*4+k];
            Store3PtrU(t[k],node.translation.data());
            StorePtrU(NormalizeSafe4(r[k],simd_float4::w_axis()),node.rotation.data());
            Store3PtrU(s[k],node.scale.data());
        }
    }
}

struct WeightedPose {const AssetPose* pose;float weight;};
AssetPose blendPoses(const LoadedAsset& asset,const std::vector<WeightedPose>& samples){
    AssetPose result;
    result.local.resize(asset.nodes.size());
    result.morphWeights=samples.front().pose->morphWeights;
    for(auto& weights:result.morphWeights)std::fill(weights.begin(),weights.end(),0.F);
    for(auto& node:result.local)node.opacity=0.F;
    std::vector<bool> opaque(asset.nodes.size(),true);
    std::vector<SoaPose> locals;
    std::vector<Job::Layer> layers;
    for(const auto& [source,weight]:samples){
        if(source->local.size()!=result.local.size())throw std::invalid_argument("Pose skeleton mismatch");
        if(source->morphWeights.size()!=result.morphWeights.size())throw std::invalid_argument("Morph pose node count mismatch");
        for(std::size_t n=0;n<result.morphWeights.size();++n){
            auto& out=result.morphWeights[n];
            const auto& in=source->morphWeights[n];
            if(out.size()!=in.size())throw std::invalid_argument("Morph pose width mismatch");
            for(std::size_t i=0;i<out.size();++i)out[i]+=weight*in[i];
        }
        if(weight==0)continue;
        for(std::size_t i=0;i<result.local.size();++i){
            opaque[i]=opaque[i] && source->local[i].opacity==1.F;
            result.local[i].opacity+=weight*source->local[i].opacity;
        }
        auto& layer=layers.emplace_back();
        layer.weight=weight;
        layer.transform=ozz::make_span(locals.emplace_back(pack(*source)));
    }
    for(std::size_t i=0;i<result.local.size();++i)
        result.local[i].opacity=opaque[i]?1.F:std::clamp(result.local[i].opacity,0.F,1.F);
    blend(result,locals.front(),layers);
    resolveAssetPose(asset,result);
    return result;
}
}

AssetPose blendAnimationPoses(const LoadedAsset& asset,const AssetPose& from,const AssetPose& to,float weight){
    if(!std::isfinite(weight)||weight<0||weight>1)throw std::invalid_argument("Pose blend weight must be in [0,1]");
    return blendPoses(asset,{{&from,1-weight},{&to,weight}});
}

AssetPose sampleAnimationBlend(const LoadedAsset& asset,
        const std::vector<azurerender::AnimationClipSample>& samples,const PreparedAssetAnimations* prepared){
    if(samples.empty()||samples.size()>32)throw std::invalid_argument("Animation blend needs one to 32 samples");
    double total=0;
    for(const auto& sample:samples){
        if(sample.clip>=asset.animations.size()||!std::isfinite(sample.time)||sample.time<0
            ||!std::isfinite(sample.weight)||sample.weight<0||!std::isfinite(sample.duration)||sample.duration<0)
            throw std::invalid_argument("Invalid animation blend sample");
        const auto& clip=prepared?prepared->animation(asset,sample.clip):asset.animations[sample.clip];
        const double actual=clip.endTime-clip.startTime;
        if(sample.duration>0&&std::abs(actual-sample.duration)>1e-4*std::max(1.,sample.duration))
            throw std::invalid_argument("Animation blend duration does not match bound clip");
        total+=sample.weight;
    }
    if(std::abs(total-1)>1e-5)throw std::invalid_argument("Animation blend weights must sum to one");
    std::vector<AssetPose> inputs;
    std::vector<WeightedPose> weighted;
    inputs.reserve(samples.size());
    for(const auto& sample:samples)if(sample.weight>0){
        auto& pose=inputs.emplace_back(sampleLocalAnimationPose(asset,sample.clip,static_cast<float>(sample.time),sample.loop,prepared));
        weighted.push_back({&pose,static_cast<float>(sample.weight/total)});
    }
    if(inputs.size()==1){
        resolveAssetPose(asset,inputs.front());
        return std::move(inputs.front());
    }
    return blendPoses(asset,weighted);
}

namespace azurerender {
namespace {
std::size_t maskedBone(const LoadedAsset& asset, const std::vector<std::string>& paths, const std::string& name) {
    const auto found = std::find(paths.begin(), paths.end(), name);
    if (found == paths.end()) throw std::invalid_argument("Unknown animation clip layer bone: " + name);
    const auto index = static_cast<std::size_t>(found - paths.begin());
    if (asset.nodes[index].usesMatrix)
        throw std::invalid_argument("Animation clip layer targets a matrix-authored bone: " + name);
    return index;
}

void checkLayerClip(const LoadedAsset& asset, const AnimationClipLayer& layer, const AnimationClipSample& sample) {
    if (sample.clip >= asset.animations.size())
        throw std::invalid_argument("Animation clip exceeds the bound model: " + layer.id);
    const auto& clip = asset.animations[sample.clip];
    const double duration = clip.endTime - clip.startTime;
    if (!std::isfinite(sample.duration) || sample.duration < 0 ||
        (sample.duration > 0 && std::abs(sample.duration - duration) > 1e-4 * std::max(1., sample.duration)))
        throw std::invalid_argument("Animation layer duration does not match bound clip: " + layer.id);
    if (layer.blendMode == AnimationClipLayerBlend::Additive &&
        !(layer.referenceSeconds >= 0 && layer.referenceSeconds <= duration))
        throw std::invalid_argument("Additive animation reference is outside the clip: " + layer.id);
}
}

void validateMaskedAnimationLayers(const LoadedAsset& asset, const std::vector<AnimationClipLayerFrame>& frames) {
    if (frames.empty()) return;
    const auto paths = frames.front().layer->graphClips.empty() ? animationSkeletonPaths(asset)
                                                                : animationLayerPaths(asset);
    for (const auto& frame : frames) {
        const auto& layer = *frame.layer;
        if (layer.graphClips.empty()) checkLayerClip(asset, layer, {layer.clip});
        else {
            if (layer.nodeWeights.size() != asset.nodes.size())
                throw std::invalid_argument("Unbound animation graph mask: " + layer.id);
            for (const auto& sample : layer.graphClips) checkLayerClip(asset, layer, sample);
            for (const auto& set : layer.visibilitySets)
                for (const auto& member : set.members)
                    if (member.first >= asset.nodes.size() || layer.nodeWeights[member.first] == 0.F)
                        throw std::invalid_argument("Visibility set targets an absent or masked node: " + set.parameter);
            for (const auto& [key, bits] : layer.morphChannels) {
                const auto& channels = asset.animations.at(key.first).channels;
                if (key.second >= asset.defaultMorphWeights.size() || std::none_of(channels.begin(),channels.end(),
                    [&](const auto& c){ return c.nodeIndex == key.second && c.path == AssetAnimationPath::Weights; }))
                    throw std::invalid_argument("Morph mask requires an authored weight channel: " + layer.id);
                const auto width = asset.defaultMorphWeights[key.second].size();
                if (width > 64 || (width < 64 && (bits >> width)))
                    throw std::invalid_argument("Morph mask exceeds the bound target count: " + layer.id);
            }
        }
        for (const auto& path : layer.bones) {
            const auto index = maskedBone(asset, paths, path);
            if (std::find(paths.begin() + index + 1, paths.end(), path) != paths.end())
                throw std::invalid_argument("Ambiguous animation mask bone: " + path);
        }
    }
}

void applyAnimationGraphLayer(const LoadedAsset& asset, AssetPose& pose, const AnimationClipLayerFrame& frame,
                              const PreparedAssetAnimations* prepared, std::vector<LayerTransformTracks>* tracks) {
    const auto& layer = *frame.layer;
    if (layer.nodeWeights.size() != asset.nodes.size() || pose.local.size() != asset.nodes.size() ||
        frame.samples.empty() || frame.samples.size() > 32)
        throw std::invalid_argument("Unbound mask or invalid graph samples: " + layer.id);
    if (tracks) tracks->assign(asset.nodes.size(), {});
    const float layerWeight = frame.effectiveWeight();
    if (layerWeight == 0) return;
    double total = 0;
    for (const auto& sample : frame.samples) {
        checkLayerClip(asset, layer, sample);
        if (!std::isfinite(sample.time) || sample.time < 0 || !std::isfinite(sample.weight) || sample.weight < 0)
            throw std::invalid_argument("Invalid animation graph layer sample: " + layer.id);
        total += sample.weight;
    }
    if (std::abs(total - 1) > 1e-5) throw std::invalid_argument("Unnormalized graph samples: " + layer.id);

    // Each sample contributes a delta from the SAME incoming pose. A missing
    // channel therefore fades to the lower layer, never to the bind pose.
    const auto incoming = pose.local;
    const auto incomingMorphs = pose.morphWeights;
    const bool additive = layer.blendMode == AnimationClipLayerBlend::Additive;
    std::vector<bool> rotations(incoming.size());
    for (const auto& sample : frame.samples) {
        if (sample.weight == 0) continue;
        const auto source = sampleLocalAnimationPose(asset, sample.clip, static_cast<float>(sample.time), sample.loop, prepared);
        std::optional<AssetPose> reference;
        if (additive) reference = sampleLocalAnimationPose(asset, sample.clip, layer.referenceSeconds, false, prepared);
        for (const auto& channel : asset.animations.at(sample.clip).channels) {
            const auto index = channel.nodeIndex;
            const float weight = layerWeight * layer.nodeWeights.at(index) * static_cast<float>(sample.weight / total);
            if (weight == 0) continue;
            const auto& src = source.local[index];
            const auto& origin = reference ? reference->local[index] : incoming[index];
            auto& dst = pose.local[index];
            switch (channel.path) {
            case AssetAnimationPath::Translation:
                for (int i = 0; i < 3; ++i) dst.translation[i] += (src.translation[i] - origin.translation[i]) * weight;
                if (tracks) (*tracks)[index].translation = true;
                break;
            case AssetAnimationPath::Scale:
                for (int i = 0; i < 3; ++i) dst.scale[i] += (src.scale[i] - origin.scale[i]) * weight;
                if (tracks) (*tracks)[index].scale = true;
                break;
            case AssetAnimationPath::Rotation: {
                const auto& base = incoming[index].rotation;
                auto next = src.rotation;
                if (reference)
                    next = quaternionProduct(base, quaternionProduct(quaternionConjugate(origin.rotation), next));
                float dot = 0;
                // Follow the already accumulated rotation, so antipodal
                // keys at a half-turn cannot cancel to the identity.
                for (int i = 0; i < 4; ++i) dot += dst.rotation[i] * next[i];
                for (int i = 0; i < 4; ++i) dst.rotation[i] += ((dot < 0 ? -next[i] : next[i]) - base[i]) * weight;
                rotations[index] = true;
                if (tracks) (*tracks)[index].rotation = true;
                break;
            }
            case AssetAnimationPath::Opacity:
                dst.opacity += (src.opacity - origin.opacity) * weight;
                break;
            case AssetAnimationPath::Weights: {
                const auto& before = reference ? reference->morphWeights.at(index) : incomingMorphs.at(index);
                const auto& next = source.morphWeights.at(index);
                auto& values = pose.morphWeights.at(index);
                if (next.size() != values.size() || before.size() != values.size())
                    throw std::invalid_argument("Animation layer morph width mismatch: " + layer.id);
                const auto mask = layer.morphChannels.find({sample.clip,index});
                for (std::size_t i = 0; i < values.size(); ++i) {
                    if (mask != layer.morphChannels.end() && (i >= 64 || !(mask->second & (std::uint64_t{1} << i))))
                        continue;
                    values[i] += (next[i] - before[i]) * weight;
                }
                break;
            }
            }
        }
    }
    // Select from the incoming pose once, even if a clip in this layer also
    // keyed opacity. The other channels, phases and sibling layers keep running.
    if (frame.selections.size() != layer.visibilitySets.size())
        throw std::invalid_argument("Missing visibility selections: " + layer.id);
    for (std::size_t i = 0; i < frame.selections.size(); ++i) {
        const auto& set = layer.visibilitySets[i];
        if (frame.selections[i] >= set.choiceCount || frame.selections[i] >= 32)
            throw std::invalid_argument("Invalid visibility selection: " + set.parameter);
        const auto bit = std::uint32_t{1} << frame.selections[i];
        for (const auto& [index, mask] : set.members) {
            const float target = (mask & bit) ? 1.F : 0.F;
            const float start = incoming.at(index).opacity;
            pose.local[index].opacity = start + (target - start) * (layerWeight * layer.nodeWeights[index]);
        }
    }
    for (std::size_t n = 0; n < incoming.size(); ++n) {
        auto& dst = pose.local[n];
        dst.opacity = std::clamp(dst.opacity, 0.F, 1.F);
        if (!rotations[n]) continue;
        using namespace ozz::math;
        auto& q = dst.rotation;
        StorePtrU(NormalizeSafe4(simd_float4::LoadPtrU(q.data()), simd_float4::LoadPtrU(incoming[n].rotation.data())), q.data());
    }
}

void applyMaskedAnimationLayers(const LoadedAsset& asset, AssetPose& pose,
        const std::vector<AnimationClipLayerFrame>& frames, const PreparedAssetAnimations* prepared) {
    applyMaskedAnimationLayers(asset,pose,frames,prepared,nullptr);
}

const std::vector<std::string>& LayerPathCache::paths(const LoadedAsset& asset) {
    if (source_ && source_!=&asset)
        throw std::invalid_argument("Animation layer path cache belongs to a different skeleton");
    if (!source_) {
        paths_=animationSkeletonPaths(asset);
        source_=&asset;
    }
    return paths_;
}

void applyMaskedAnimationLayers(const LoadedAsset& asset, AssetPose& pose,
        const std::vector<AnimationClipLayerFrame>& frames, const PreparedAssetAnimations* prepared,
        LayerPathCache* cache) {
    using namespace ozz::math;
    if(pose.local.size()!=asset.nodes.size())throw std::invalid_argument("Pose skeleton mismatch");
    const auto active = [](const auto& frame) { return frame.effectiveWeight() > 0; };
    if (std::none_of(frames.begin(), frames.end(), active)) return;
    LayerPathCache local;
    for (const auto& frame : frames) {
        if (!active(frame)) continue;
        const auto& layer = *frame.layer;
        if (!layer.graphClips.empty()) {
            applyAnimationGraphLayer(asset, pose, frame, prepared);
            continue;
        }
        const auto& paths = (cache ? *cache : local).paths(asset);
        const auto& clip = asset.animations.at(layer.clip);
        const auto source = sampleLocalAnimationPose(asset, layer.clip, static_cast<float>(frame.time), layer.loop, prepared);
        const bool additive=layer.blendMode==AnimationClipLayerBlend::Additive;
        auto base=pack(pose);
        auto target=pack(source);
        std::optional<AssetPose> reference;
        if(additive){
            reference=sampleLocalAnimationPose(asset,layer.clip,layer.referenceSeconds,false,prepared);
            const auto origin=pack(*reference);
            for(std::size_t i=0;i<target.size();++i){
                target[i].translation=target[i].translation-origin[i].translation;
                target[i].rotation=Conjugate(origin[i].rotation)*target[i].rotation;
                // glTF layers author absolute scale differences, whereas ozz
                // additive scale is multiplicative. Preserve zero base scales.
                base[i].scale=base[i].scale+(target[i].scale-origin[i].scale)*simd_float4::Load1(layer.weight);
                target[i].scale=SoaFloat3::one();
            }
        }
        std::vector<SimdFloat4> mask(base.size(),simd_float4::zero());
        // A visibility-only layer must leave the animated attachment transform intact.
        enum Track : unsigned char { Transform = 1, Opacity = 2, Weights = 4 };
        std::vector<unsigned char> tracks(asset.nodes.size(), 0);
        for (const auto& channel : clip.channels) {
            const auto track = channel.path == AssetAnimationPath::Opacity ? Opacity :
                               channel.path == AssetAnimationPath::Weights ? Weights : Transform;
            tracks.at(channel.nodeIndex) |= track;
        }
        for(const auto& path:layer.bones){
            const auto index=maskedBone(asset,paths,path);
            if (tracks[index] & Opacity) {
                auto& value = pose.local[index].opacity;
                const float next = source.local[index].opacity;
                value = reference
                    ? std::clamp(value + (next - reference->local[index].opacity) * layer.weight, 0.F, 1.F)
                    : value * (1.F - layer.weight) + next * layer.weight;
            }
            if (!(tracks[index] & Opacity) || (tracks[index] & Transform)) {
                auto& group=mask.at(index/4);
                group=SetI(group,simd_float4::one(),static_cast<int>(index%4));
            }
            auto& weights = pose.morphWeights.at(index);
            if (!weights.empty() && (tracks[index] & Weights)) {
                const auto& next = source.morphWeights.at(index);
                const auto& baseline = reference ? reference->morphWeights.at(index) : weights;
                for (std::size_t target = 0; target < weights.size(); ++target)
                    weights[target] += (next.at(target) - baseline.at(target)) * layer.weight;
            }
        }
        std::vector<Job::Layer> input(1);
        input[0].weight=layer.weight;
        input[0].transform=ozz::make_span(target);
        input[0].joint_weights=ozz::make_span(mask);
        blend(pose,base,input,additive,&mask);
    }
    resolveAssetPose(asset, pose);
}
}
