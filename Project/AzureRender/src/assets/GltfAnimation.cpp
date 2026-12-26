#include "assets/GltfImportInternal.hpp"
#include "animation/MaskedAnimation.hpp"
#include <ozz/animation/runtime/local_to_model_job.h>
#include <ozz/animation/runtime/skeleton.h>
#include <ozz/base/io/archive.h>
#include <ozz/base/io/stream.h>
#include <ozz/base/maths/simd_math.h>
#include <ozz/base/maths/soa_transform.h>
#include "scene/TransformEditing.hpp"

#include <tiny_gltf.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>

struct OzzSkeletonBinding {
    ozz::animation::Skeleton skeleton;
    std::vector<std::size_t> nodes;
};

namespace {

std::shared_ptr<const OzzSkeletonBinding> importOzzSkeleton(
    const tinygltf::Model& model,const LoadedAsset& asset) {
    using namespace ozz::io;
    using ozz::animation::Skeleton;
    constexpr std::string_view extension="AZURE_ozz_skeleton";
    const auto it=model.extensions.find(std::string(extension));
    if(it==model.extensions.end())return {};
    const auto fail=[] {throw std::invalid_argument("Invalid AZURE_ozz_skeleton");};
    const auto& value=it->second;
    if(!value.IsObject() || !value.Has("bufferView") || !value.Get("bufferView").IsInt() ||
       std::find(model.extensionsUsed.begin(),model.extensionsUsed.end(),extension)==model.extensionsUsed.end())
        fail();
    const auto& view=model.bufferViews.at(value.Get("bufferView").Get<int>());
    const auto& buffer=model.buffers.at(view.buffer).data;
    constexpr int tagLength=ozz::io::internal::Tag<const Skeleton>::kTagLength;
    constexpr std::size_t headerSize=1+tagLength+sizeof(std::uint32_t)+2*sizeof(std::int32_t);
    if(view.byteOffset>buffer.size() || view.byteLength>buffer.size()-view.byteOffset ||
       view.byteLength<headerSize || view.byteLength>1024*1024 || asset.nodes.empty() ||
       asset.nodes.size()>Skeleton::kMaxJoints || buffer[view.byteOffset]>1)
        fail();
    const ozz::span<const unsigned char> bytes{buffer.data()+view.byteOffset,view.byteLength};
    MemoryStream stream;
    if(stream.Write(bytes.data(),bytes.size())!=bytes.size() || stream.Seek(0,Stream::kSet))fail();
    IArchive archive(&stream);
    if(!archive.TestTag<Skeleton>() || stream.Seek(tagLength,Stream::kCurrent))fail();
    // Check the archive's allocation and terminated names before reading the skeleton.
    std::uint32_t version;
    std::int32_t count,namesLength;
    archive >> version;
    archive >> count;
    archive >> namesLength;
    if(version!=2 || count!=static_cast<std::int32_t>(asset.nodes.size()) || namesLength<count)
        fail();
    const std::size_t namesBytes=namesLength;
    const std::size_t transformBytes=((count+3)/4)*sizeof(ozz::math::SoaTransform);
    if(bytes.size()!=headerSize+namesBytes+count*sizeof(std::int16_t)+transformBytes)fail();
    const auto names=bytes.subspan(headerSize,namesBytes);
    if(names.back()!=0 || std::count(names.begin(),names.end(),0)!=count)fail();
    if(stream.Seek(1,Stream::kSet))fail();
    auto rig=std::make_shared<OzzSkeletonBinding>();
    archive >> rig->skeleton;
    const auto parents=rig->skeleton.joint_parents();
    std::vector<bool> seen(count);
    for(int joint=0;joint<count;++joint){
        const std::string_view name=rig->skeleton.joint_names()[joint];
        const auto separator=name.find('/');
        if(separator==std::string_view::npos)fail();
        std::size_t node=0;
        const auto end=name.data()+separator;
        const auto parsed=std::from_chars(name.data(),end,node);
        if(parsed.ec!=std::errc{} || parsed.ptr!=end || node>=asset.nodes.size() || seen[node])fail();
        const auto& source=asset.nodes[node];
        const int parent=parents[joint];
        if(parent<-1 || parent>=joint || source.usesMatrix || source.name!=name.substr(separator+1) ||
           source.parent!=(parent<0 ? -1 : static_cast<int>(rig->nodes[parent])))fail();
        seen[node]=true;
        rig->nodes.push_back(node);
    }
    return rig;
}

} // namespace

namespace {
using azurerender::gltf::Matrix4;
using azurerender::gltf::accessorData;
using azurerender::gltf::accessorStride;
using azurerender::gltf::identityMatrix;
using azurerender::gltf::multiply;
using azurerender::gltf::nodeTransform;

std::vector<Matrix4> calculateNodeWorldTransforms(
    const tinygltf::Model& model) {
    std::vector<int> parents(model.nodes.size(), -1);
    for (std::size_t parent = 0; parent < model.nodes.size(); ++parent) {
        for (const int child : model.nodes[parent].children) {
            parents.at(static_cast<std::size_t>(child)) =
                static_cast<int>(parent);
        }
    }

    std::vector<Matrix4> worldTransforms(
        model.nodes.size(),
        identityMatrix());
    std::vector<bool> calculated(model.nodes.size(), false);
    std::function<const Matrix4&(std::size_t)> calculate =
        [&](const std::size_t index) -> const Matrix4& {
        if (calculated[index]) {
            return worldTransforms[index];
        }
        const Matrix4 local = nodeTransform(model.nodes[index]);
        const int parent = parents[index];
        worldTransforms[index] = parent >= 0
            ? multiply(calculate(static_cast<std::size_t>(parent)), local)
            : local;
        calculated[index] = true;
        return worldTransforms[index];
    };
    for (std::size_t index = 0; index < model.nodes.size(); ++index) {
        calculate(index);
    }
    return worldTransforms;
}

const tinygltf::Value* nodeOpacityExtension(const tinygltf::ExtensionMap& extensions,
    const tinygltf::Model& model, std::initializer_list<const char*> fields) {
    const auto found=extensions.find("AZURE_node_opacity");
    if(found==extensions.end())return nullptr;
    const auto& value=found->second;
    if(std::find(model.extensionsUsed.begin(),model.extensionsUsed.end(),"AZURE_node_opacity")==model.extensionsUsed.end())
        throw std::invalid_argument("AZURE_node_opacity must be declared in extensionsUsed");
    if(!value.IsObject()||!value.Has("schemaVersion")||!value.Get("schemaVersion").IsNumber()
        ||value.Get("schemaVersion").GetNumberAsDouble()!=1)
        throw std::invalid_argument("AZURE_node_opacity requires schemaVersion 1");
    for(const auto& field:value.Get<tinygltf::Value::Object>()) {
        const bool known=std::any_of(fields.begin(),fields.end(),[&](const char* name){return field.first==name;});
        if(!known)throw std::invalid_argument("AZURE_node_opacity contains an unknown field: "+field.first);
    }
    return &value;
}

std::uint32_t nodeOpacityIndex(const tinygltf::Value& owner,const char* field,std::size_t limit) {
    if(!owner.IsObject()||!owner.Has(field)||!owner.Get(field).IsNumber())
        throw std::invalid_argument(std::string("AZURE_node_opacity requires index ")+field);
    const double value=owner.Get(field).GetNumberAsDouble();
    if(!std::isfinite(value)||value<0||value>=limit||std::floor(value)!=value)
        throw std::invalid_argument(std::string("AZURE_node_opacity invalid index ")+field);
    return static_cast<std::uint32_t>(value);
}

void loadNodes(const tinygltf::Model& model, LoadedAsset& asset) {
    asset.nodes.resize(model.nodes.size());
    for (std::size_t index = 0; index < model.nodes.size(); ++index) {
        const tinygltf::Node& source = model.nodes[index];
        AssetNode& destination = asset.nodes[index];
        destination.name = source.name;
        if(const auto* extension=nodeOpacityExtension(source.extensions,model,{"schemaVersion","opacity"})) {
            if(!extension->Has("opacity")||!extension->Get("opacity").IsNumber())
                throw std::invalid_argument("AZURE_node_opacity requires numeric opacity");
            const double value=extension->Get("opacity").GetNumberAsDouble();
            if(!std::isfinite(value)||value<0||value>1)
                throw std::invalid_argument("AZURE_node_opacity opacity must be in [0,1]");
            destination.opacity=static_cast<float>(value);
        }
        if (source.translation.size() == 3) {
            std::transform(
                source.translation.begin(),
                source.translation.end(),
                destination.translation.begin(),
                [](const double value) { return static_cast<float>(value); });
        }
        if (source.rotation.size() == 4) {
            std::transform(
                source.rotation.begin(),
                source.rotation.end(),
                destination.rotation.begin(),
                [](const double value) { return static_cast<float>(value); });
        }
        if (source.scale.size() == 3) {
            std::transform(
                source.scale.begin(),
                source.scale.end(),
                destination.scale.begin(),
                [](const double value) { return static_cast<float>(value); });
        }
        destination.usesMatrix = source.matrix.size() == 16;
        const Matrix4 local = nodeTransform(source);
        std::transform(
            local.begin(),
            local.end(),
            destination.localMatrix.begin(),
            [](const double value) { return static_cast<float>(value); });
        for (const int child : source.children) {
            asset.nodes.at(static_cast<std::size_t>(child)).parent =
                static_cast<std::int32_t>(index);
        }
    }
}

void loadJointMatrices(
    const tinygltf::Model& model,
    const std::vector<Matrix4>& nodeWorldTransforms,
    LoadedAsset& asset) {
    if (model.skins.empty()) {
        std::array<float, 16> identity{};
        const Matrix4 sourceIdentity = identityMatrix();
        std::transform(
            sourceIdentity.begin(),
            sourceIdentity.end(),
            identity.begin(),
            [](const double value) { return static_cast<float>(value); });
        asset.jointMatrices.push_back(identity);
        return;
    }
    if (model.skins.size() != 1) {
        throw std::runtime_error(
            "The current renderer supports one glTF skin per asset");
    }

    const tinygltf::Skin& skin = model.skins.front();
    if (skin.joints.empty()) {
        throw std::runtime_error("glTF skin contains no joints");
    }
    std::vector<Matrix4> inverseBindMatrices(
        skin.joints.size(),
        identityMatrix());
    if (skin.inverseBindMatrices >= 0) {
        const auto& accessor = model.accessors.at(
            static_cast<std::size_t>(skin.inverseBindMatrices));
        if (accessor.type != TINYGLTF_TYPE_MAT4
            || accessor.componentType != TINYGLTF_COMPONENT_TYPE_FLOAT
            || accessor.count != skin.joints.size()) {
            throw std::runtime_error(
                "Unsupported inverse bind matrix accessor layout");
        }
        const unsigned char* source = accessorData(model, accessor);
        const std::size_t stride = accessorStride(model, accessor);
        for (std::size_t index = 0; index < skin.joints.size(); ++index) {
            std::array<float, 16> values{};
            std::memcpy(
                values.data(),
                source + index * stride,
                sizeof(values));
            std::transform(
                values.begin(),
                values.end(),
                inverseBindMatrices[index].begin(),
                [](const float value) { return static_cast<double>(value); });
        }
    }

    asset.jointMatrices.reserve(skin.joints.size());
    asset.jointNodes.reserve(skin.joints.size());
    asset.inverseBindMatrices.reserve(skin.joints.size());
    for (std::size_t index = 0; index < skin.joints.size(); ++index) {
        const int jointNode = skin.joints[index];
        const Matrix4 jointMatrix = multiply(
            nodeWorldTransforms.at(static_cast<std::size_t>(jointNode)),
            inverseBindMatrices[index]);
        std::array<float, 16> gpuMatrix{};
        std::transform(
            jointMatrix.begin(),
            jointMatrix.end(),
            gpuMatrix.begin(),
            [](const double value) { return static_cast<float>(value); });
        std::array<float, 16> inverseBind{};
        std::transform(
            inverseBindMatrices[index].begin(),
            inverseBindMatrices[index].end(),
            inverseBind.begin(),
            [](const double value) { return static_cast<float>(value); });
        asset.jointNodes.push_back(
            static_cast<std::uint32_t>(jointNode));
        asset.inverseBindMatrices.push_back(inverseBind);
        asset.jointMatrices.push_back(gpuMatrix);
    }
    asset.hasSkin = true;
}

// Rigid mesh nodes share the deformation palette with real skin joints.
// Vertices retain their baked bind placement; pose * inverse(bind) supplies
// only the node's animated delta. Existing skin indices remain unchanged.
std::vector<int> loadRigidNodeJoints(const tinygltf::Model& model,
    const std::vector<Matrix4>& world, LoadedAsset& asset) {
    std::vector<int> mapping(model.nodes.size(),-1);
    if(model.animations.empty() && model.skins.empty())return mapping;
    for(std::size_t node=0;node<model.nodes.size();++node) {
        if(model.nodes[node].mesh<0 || model.nodes[node].skin>=0)continue;
        if(!asset.hasSkin)asset.jointMatrices.clear(); // Remove fallback identity.
        std::array<float,16> bind{};
        std::transform(world[node].begin(),world[node].end(),bind.begin(),
            [](double v){return static_cast<float>(v);});
        const auto inverse=azurerender::scene::inverseAffine(bind);
        mapping[node]=static_cast<int>(asset.jointMatrices.size());
        asset.jointNodes.push_back(static_cast<std::uint32_t>(node));
        asset.inverseBindMatrices.push_back(inverse);
        asset.jointMatrices.push_back({1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1});
        asset.hasSkin=true;
    }
    return mapping;
}

void loadAnimations(const tinygltf::Model& model,LoadedAsset& asset) {
    asset.defaultMorphWeights.resize(model.nodes.size());
    for(std::size_t i=0;i<model.nodes.size();++i){
        const auto& n=model.nodes[i];if(n.mesh<0)continue;const auto& m=model.meshes.at(n.mesh);
        const auto count=m.primitives.empty()?0:m.primitives.front().targets.size();
        if(count>kMorphTargetBudget)throw std::invalid_argument("glTF node "+std::to_string(i)+" has "+std::to_string(count)+" Morph targets; this renderer supports at most "+std::to_string(kMorphTargetBudget));
        for(const auto& primitive:m.primitives)if(primitive.targets.size()!=count)throw std::invalid_argument("Mesh primitive morph counts differ");
        const auto& source=n.weights.empty()?m.weights:n.weights;
        if(!source.empty()&&source.size()!=count)throw std::invalid_argument("Morph default weight count mismatch");
        auto& weights=asset.defaultMorphWeights[i];weights.assign(count,0);
        for(std::size_t t=0;t<source.size();++t){if(!std::isfinite(source[t]))throw std::invalid_argument("Morph default weight must be finite");weights[t]=static_cast<float>(source[t]);}
    }
    for(const auto& source:model.animations){
        AssetAnimation animation;animation.name=source.name;animation.startTime=std::numeric_limits<float>::max();
        const auto appendChannel=[&](int sourceSampler,std::uint32_t nodeIndex,AssetAnimationPath path){
            if(nodeIndex>=asset.nodes.size()||sourceSampler<0||static_cast<std::size_t>(sourceSampler)>=source.samplers.size())
                throw std::invalid_argument("Invalid animation channel target");
            AssetAnimationChannel channel;channel.nodeIndex=nodeIndex;channel.path=path;
            if(path!=AssetAnimationPath::Weights&&path!=AssetAnimationPath::Opacity&&asset.nodes[channel.nodeIndex].usesMatrix)throw std::invalid_argument("Animation cannot target a matrix-authored node");
            const auto& src=source.samplers.at(sourceSampler);AssetAnimationSampler sampler;auto& curve=sampler.curve;
            curve.rotation=channel.path==AssetAnimationPath::Rotation;
            curve.width=path==AssetAnimationPath::Opacity?1:path==AssetAnimationPath::Weights?asset.defaultMorphWeights[channel.nodeIndex].size():curve.rotation?4:3;
            if(src.interpolation=="STEP"){curve.interpolation=CurveInterpolation::Step;sampler.interpolation=AssetAnimationInterpolation::Step;}
            else if(src.interpolation=="CUBICSPLINE"){curve.interpolation=CurveInterpolation::CubicSpline;sampler.interpolation=AssetAnimationInterpolation::CubicSpline;}
            else if(src.interpolation!="LINEAR"&&!src.interpolation.empty())throw std::invalid_argument("Unknown animation interpolation");
            const auto& input=model.accessors.at(src.input);const auto& output=model.accessors.at(src.output);
            const bool scalar=path==AssetAnimationPath::Weights||path==AssetAnimationPath::Opacity;
            const int expected=scalar?TINYGLTF_TYPE_SCALAR:curve.rotation?TINYGLTF_TYPE_VEC4:TINYGLTF_TYPE_VEC3;
            if(input.type!=TINYGLTF_TYPE_SCALAR||input.componentType!=TINYGLTF_COMPONENT_TYPE_FLOAT||output.type!=expected||output.componentType!=TINYGLTF_COMPONENT_TYPE_FLOAT)
                throw std::invalid_argument("Animation accessor does not match target path");
            curve.times.resize(input.count);for(std::size_t i=0;i<input.count;++i)std::memcpy(&curve.times[i],accessorData(model,input)+i*accessorStride(model,input),4);
            const std::size_t components=scalar?1:curve.width;
            curve.values.resize(output.count*components);for(std::size_t i=0;i<output.count;++i)std::memcpy(curve.values.data()+i*components,accessorData(model,output)+i*accessorStride(model,output),components*4);
            validateCurve(curve);sampler.inputTimes=curve.times;
            if(path==AssetAnimationPath::Opacity) {
                const std::size_t stride=curve.interpolation==CurveInterpolation::CubicSpline?3:1;
                for(std::size_t key=0;key<curve.times.size();++key) {
                    const float value=curve.values[key*stride+(stride==3?1:0)];
                    if(value<0||value>1)throw std::invalid_argument("AZURE_node_opacity animation keys must be in [0,1]");
                }
            }
            if(channel.path!=AssetAnimationPath::Weights){sampler.outputValues.resize(output.count);for(std::size_t i=0;i<output.count;++i)std::copy_n(curve.values.begin()+i*components,components,sampler.outputValues[i].begin());}
            animation.startTime=std::min(animation.startTime,curve.times.front());animation.endTime=std::max(animation.endTime,curve.times.back());
            channel.samplerIndex=static_cast<std::uint32_t>(animation.samplers.size());animation.samplers.push_back(std::move(sampler));animation.channels.push_back(channel);
        };
        for(const auto& c:source.channels){
            AssetAnimationPath path;
            if(c.target_path=="translation")path=AssetAnimationPath::Translation;
            else if(c.target_path=="rotation")path=AssetAnimationPath::Rotation;
            else if(c.target_path=="scale")path=AssetAnimationPath::Scale;
            else if(c.target_path=="weights")path=AssetAnimationPath::Weights;
            else throw std::invalid_argument("Unsupported glTF animation target path");
            appendChannel(c.sampler,static_cast<std::uint32_t>(c.target_node),path);
        }
        if(const auto* extension=nodeOpacityExtension(source.extensions,model,{"schemaVersion","channels"})) {
            if(!extension->Has("channels")||!extension->Get("channels").IsArray()||extension->Get("channels").ArrayLen()==0)
                throw std::invalid_argument("AZURE_node_opacity requires nonempty channels");
            std::set<std::uint32_t> targets;
            for(const auto& channel:extension->Get("channels").Get<tinygltf::Value::Array>()) {
                const auto node=nodeOpacityIndex(channel,"node",asset.nodes.size());
                const auto sampler=nodeOpacityIndex(channel,"sampler",source.samplers.size());
                if(channel.Get<tinygltf::Value::Object>().size()!=2||!targets.insert(node).second)
                    throw std::invalid_argument("AZURE_node_opacity contains unknown fields or a duplicate node channel");
                appendChannel(static_cast<int>(sampler),node,AssetAnimationPath::Opacity);
            }
        }
        if(animation.channels.empty())animation.startTime=animation.endTime=0;
        asset.animations.push_back(std::move(animation));
    }
}

std::uint32_t readUnsignedComponent(
    const unsigned char* source,
    const int componentType) {
    if (componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE) {
        return *source;
    }
    if (componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT) {
        std::uint16_t value = 0;
        std::memcpy(&value, source, sizeof(value));
        return value;
    }
    if (componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT) {
        std::uint32_t value = 0;
        std::memcpy(&value, source, sizeof(value));
        return value;
    }
    throw std::runtime_error("Unsupported JOINTS_0 component type");
}

float readWeightComponent(
    const unsigned char* source,
    const int componentType,
    const bool normalized) {
    if (componentType == TINYGLTF_COMPONENT_TYPE_FLOAT) {
        float value = 0.0F;
        std::memcpy(&value, source, sizeof(value));
        return value;
    }
    if (!normalized) {
        throw std::runtime_error(
            "Integer WEIGHTS_0 accessor must be normalized");
    }
    if (componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE) {
        return static_cast<float>(*source) / 255.0F;
    }
    if (componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT) {
        std::uint16_t value = 0;
        std::memcpy(&value, source, sizeof(value));
        return static_cast<float>(value) / 65535.0F;
    }
    throw std::runtime_error("Unsupported WEIGHTS_0 component type");
}

std::size_t componentByteSize(const int componentType) {
    if (componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE) {
        return sizeof(std::uint8_t);
    }
    if (componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT) {
        return sizeof(std::uint16_t);
    }
    if (componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT
        || componentType == TINYGLTF_COMPONENT_TYPE_FLOAT) {
        return sizeof(std::uint32_t);
    }
    throw std::runtime_error("Unsupported glTF skin component type");
}

void copySkinAttributes(
    const tinygltf::Model& model,
    const tinygltf::Primitive& primitive,
    std::vector<AssetVertex>& vertices) {
    const auto jointsAttribute = primitive.attributes.find("JOINTS_0");
    const auto weightsAttribute = primitive.attributes.find("WEIGHTS_0");
    bool preserveWeightCodes = false;
    if (primitive.extras.IsObject()
        && primitive.extras.Has("azurePreserveSkinWeightCodes")) {
        const auto& setting = primitive.extras.Get("azurePreserveSkinWeightCodes");
        if (!setting.IsBool()) {
            throw std::runtime_error("azurePreserveSkinWeightCodes requires a boolean");
        }
        preserveWeightCodes = setting.Get<bool>();
    }
    if (!preserveWeightCodes && jointsAttribute == primitive.attributes.end()
        && weightsAttribute == primitive.attributes.end()) {
        return;
    }
    if (jointsAttribute == primitive.attributes.end()
        || weightsAttribute == primitive.attributes.end()) {
        throw std::runtime_error(
            "Skinned glTF primitive must provide both JOINTS_0 and WEIGHTS_0");
    }

    const auto& jointsAccessor =
        model.accessors.at(static_cast<std::size_t>(jointsAttribute->second));
    const auto& weightsAccessor =
        model.accessors.at(static_cast<std::size_t>(weightsAttribute->second));
    if (jointsAccessor.type != TINYGLTF_TYPE_VEC4
        || weightsAccessor.type != TINYGLTF_TYPE_VEC4
        || jointsAccessor.count != vertices.size()
        || weightsAccessor.count != vertices.size()) {
        throw std::runtime_error("Unsupported glTF skin attribute layout");
    }
    if (preserveWeightCodes
        && (weightsAccessor.componentType != TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT
            || !weightsAccessor.normalized
            || jointsAccessor.normalized
            || (jointsAccessor.componentType != TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE
                && jointsAccessor.componentType != TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT))) {
        throw std::runtime_error(
            "azurePreserveSkinWeightCodes requires normalized UNSIGNED_SHORT weights "
            "and unsigned byte or unsigned short joints");
    }

    const unsigned char* jointsSource = accessorData(model, jointsAccessor);
    const unsigned char* weightsSource = accessorData(model, weightsAccessor);
    const std::size_t jointsStride = accessorStride(model, jointsAccessor);
    const std::size_t weightsStride = accessorStride(model, weightsAccessor);
    const std::size_t jointComponentSize =
        componentByteSize(jointsAccessor.componentType);
    const std::size_t weightComponentSize =
        componentByteSize(weightsAccessor.componentType);
    for (std::size_t vertexIndex = 0;
         vertexIndex < vertices.size();
         ++vertexIndex) {
        float weightSum = 0.0F;
        std::uint32_t weightCodeSum = 0;
        for (std::size_t component = 0; component < 4; ++component) {
            vertices[vertexIndex].joints[component] =
                readUnsignedComponent(
                    jointsSource + vertexIndex * jointsStride
                        + component * jointComponentSize,
                    jointsAccessor.componentType);
            const auto* source = weightsSource + vertexIndex * weightsStride
                + component * weightComponentSize;
            if (preserveWeightCodes) {
                const auto code = readUnsignedComponent(source, weightsAccessor.componentType);
                weightCodeSum += code;
                vertices[vertexIndex].weights[component] = static_cast<float>(code) / 65535.0F;
            } else {
                const float weight = readWeightComponent(
                    source, weightsAccessor.componentType, weightsAccessor.normalized);
                vertices[vertexIndex].weights[component] = weight;
                weightSum += weight;
            }
        }
        if (preserveWeightCodes) {
            if (weightCodeSum < 65534 || weightCodeSum > 65536) {
                throw std::runtime_error(
                    "azurePreserveSkinWeightCodes requires a weight sum within one UNORM16 code");
            }
            continue;
        }
        if (weightSum <= 1.0e-8F) {
            vertices[vertexIndex].joints = {};
            vertices[vertexIndex].weights = {1.0F, 0.0F, 0.0F, 0.0F};
            continue;
        }
        for (float& weight : vertices[vertexIndex].weights) {
            weight /= weightSum;
        }
    }
}

void copyMorphTargets(const tinygltf::Model& model,const tinygltf::Primitive& primitive,
    std::vector<AssetVertex>& vertices,std::uint32_t& morphCount) {
    morphCount=static_cast<std::uint32_t>(primitive.targets.size());
    // The first two position streams retain the legacy vertex layout.
    for(std::size_t t=0;t<std::min<std::size_t>(2,primitive.targets.size());++t){
        const auto found=primitive.targets[t].find("POSITION");if(found==primitive.targets[t].end())continue;
        const auto& a=model.accessors.at(found->second);
        if(a.type!=TINYGLTF_TYPE_VEC3||a.componentType!=TINYGLTF_COMPONENT_TYPE_FLOAT||a.count!=vertices.size())
            throw std::invalid_argument("Invalid morph POSITION accessor");
        for(std::size_t v=0;v<vertices.size();++v)
            std::memcpy((t?vertices[v].morph1:vertices[v].morph0).data(),accessorData(model,a)+v*accessorStride(model,a),12);
    }
}

} // namespace

namespace azurerender::gltf {

void loadNodesAndSkeleton(const tinygltf::Model& model, LoadedAsset& asset) {
    loadNodes(model, asset);
    asset.ozzSkeleton=importOzzSkeleton(model,asset);
}

std::vector<int> loadAnimationData(const tinygltf::Model& model, LoadedAsset& asset) {
    const std::vector<Matrix4> nodeWorldTransforms =
        calculateNodeWorldTransforms(model);
    asset.nodeWorldMatrices.resize(nodeWorldTransforms.size());
    for (std::size_t index = 0; index < nodeWorldTransforms.size(); ++index) {
        std::transform(
            nodeWorldTransforms[index].begin(),
            nodeWorldTransforms[index].end(),
            asset.nodeWorldMatrices[index].begin(),
            [](const double value) { return static_cast<float>(value); });
    }
    loadJointMatrices(model, nodeWorldTransforms, asset);
    auto rigidJoints = loadRigidNodeJoints(model, nodeWorldTransforms, asset);
    loadAnimations(model, asset);
    return rigidJoints;
}

void readVertexDeformation(const tinygltf::Model& model, const tinygltf::Primitive& primitive,
                           std::vector<AssetVertex>& vertices, LoadedAsset& asset) {
    copySkinAttributes(model, primitive, vertices);
    std::uint32_t morphCount = 0;
    copyMorphTargets(model, primitive, vertices, morphCount);
    if (morphCount > asset.morphTargetCount) {
        asset.morphTargetCount = morphCount;
    }
}

void appendMorphRange(const tinygltf::Model& model, const tinygltf::Primitive& primitive,
                      std::uint32_t nodeIndex, std::uint32_t baseVertex, const Matrix4& transform,
                      bool skinned, const std::vector<std::array<float, 2>>& directionLengths,
                      LoadedAsset& asset) {
    // Geometry records one pair of direction lengths per vertex before appending this range.
    const auto vertexCount = directionLengths.size();
    MorphTargetRange range;range.node=nodeIndex;range.firstVertex=baseVertex;range.vertexCount=static_cast<std::uint32_t>(vertexCount);
    const auto& mesh=model.meshes.at(model.nodes.at(nodeIndex).mesh);
    for(std::size_t t=0;t<primitive.targets.size();++t){
        MorphTargetData target;
        if(mesh.extras.IsObject()&&mesh.extras.Has("targetNames")){
            const auto& names=mesh.extras.Get("targetNames");
            if(!names.IsArray()||names.ArrayLen()!=primitive.targets.size()||!names.Get(static_cast<int>(t)).IsString())throw std::invalid_argument("Invalid morph target names");
            target.name=names.Get(static_cast<int>(t)).Get<std::string>();
        }
        if (target.name.empty()) {
            target.generatedName = true;
            target.name = "target-" + std::to_string(t);
        }
        const char* semantics[]={"POSITION","NORMAL","TANGENT"};
        std::vector<std::array<float,3>>* outputs[]={&target.positions,&target.normals,&target.tangents};
        for(unsigned semantic=0;semantic<3;++semantic){
            auto& values=*outputs[semantic];values.resize(vertexCount);
            const auto found=primitive.targets[t].find(semantics[semantic]);if(found==primitive.targets[t].end())continue;
            const auto& a=model.accessors.at(found->second);
            if(a.type!=TINYGLTF_TYPE_VEC3||a.componentType!=TINYGLTF_COMPONENT_TYPE_FLOAT||a.count!=vertexCount)throw std::invalid_argument("Invalid morph target accessor");
            for(std::size_t v=0;v<values.size();++v){
                std::memcpy(values[v].data(),accessorData(model,a)+v*accessorStride(model,a),12);
                for(float value:values[v])if(!std::isfinite(value))throw std::invalid_argument("Morph delta must be finite");
                if(!skinned){
                    const auto delta=values[v];
                    // Position and tangent deltas transform as vectors. Normal deltas
                    // use the same inverse transpose as the base normal.
                    if(semantic==1){
                        const double a00=transform[0],a01=transform[4],a02=transform[8],a10=transform[1],a11=transform[5],a12=transform[9],a20=transform[2],a21=transform[6],a22=transform[10];
                        const double det=a00*(a11*a22-a12*a21)-a01*(a10*a22-a12*a20)+a02*(a10*a21-a11*a20);
                        if(std::abs(det)<1e-12)throw std::invalid_argument("Singular morph node transform");
                        values[v]={static_cast<float>(((a11*a22-a12*a21)*delta[0]+(a12*a20-a10*a22)*delta[1]+(a10*a21-a11*a20)*delta[2])/det),
                            static_cast<float>(((a02*a21-a01*a22)*delta[0]+(a00*a22-a02*a20)*delta[1]+(a01*a20-a00*a21)*delta[2])/det),
                            static_cast<float>(((a01*a12-a02*a11)*delta[0]+(a02*a10-a00*a12)*delta[1]+(a00*a11-a01*a10)*delta[2])/det)};
                    }else for(unsigned axis=0;axis<3;++axis)values[v][axis]=static_cast<float>(transform[axis]*delta[0]+transform[4+axis]*delta[1]+transform[8+axis]*delta[2]);
                    if(semantic>0){const float length=directionLengths[v][semantic-1];
                        if(length<1e-12F)throw std::invalid_argument("Degenerate morph direction basis");
                        for(auto& value:values[v])value/=length;
                    }
                }
            }
        }
        range.targets.push_back(std::move(target));
    }
    asset.morphRanges.push_back(std::move(range));
}

} // namespace azurerender::gltf

namespace {
AssetPose localBindPose(const LoadedAsset& asset) {
    AssetPose pose;
    for(const auto& node:asset.nodes){
        if(!std::isfinite(node.opacity)||node.opacity<0||node.opacity>1)
            throw std::invalid_argument("Pose node opacity must be in [0,1]");
        pose.local.push_back({node.translation,node.rotation,node.scale,node.opacity});
    }
    pose.morphWeights=asset.defaultMorphWeights;
    return pose;
}

using ozz::math::Float4x4;
Float4x4 poseMatrix(const std::array<float,16>& elements) {
    Float4x4 result;
    for(int i=0;i<4;++i)result.cols[i]=ozz::math::simd_float4::LoadPtrU(elements.data()+4*i);
    return result;
}
void storeMatrix(const Float4x4& source,std::array<float,16>& output) {
    for(int i=0;i<4;++i)ozz::math::StorePtrU(source.cols[i],output.data()+4*i);
}

void resolveOzzModels(const OzzSkeletonBinding& rig, AssetPose& pose) {
    using namespace ozz::math;
    std::vector<SoaTransform> locals(rig.skeleton.num_soa_joints());
    for(std::size_t group=0;group<locals.size();++group){
        SimdFloat4 translation[4],rotation[4],scale[4];
        for(std::size_t lane=0;lane<4;++lane){
            const auto joint=group*4+lane;
            const auto node=joint<rig.nodes.size()?pose.local[rig.nodes[joint]]:AssetNodePose{};
            translation[lane]=simd_float4::Load3PtrU(node.translation.data());
            rotation[lane]=NormalizeSafe4(simd_float4::LoadPtrU(node.rotation.data()),simd_float4::w_axis());
            scale[lane]=simd_float4::Load3PtrU(node.scale.data());
        }
        Transpose4x3(translation,&locals[group].translation.x);
        Transpose4x4(rotation,&locals[group].rotation.x);
        Transpose4x3(scale,&locals[group].scale.x);
    }
    std::vector<Float4x4> models(rig.nodes.size());
    ozz::animation::LocalToModelJob job;
    job.skeleton=&rig.skeleton;
    job.input=ozz::make_span(locals);
    job.output=ozz::make_span(models);
    if(!job.Run())throw std::runtime_error("Cannot evaluate ozz skeleton");
    const auto parents=rig.skeleton.joint_parents();
    for(std::size_t joint=0;joint<rig.nodes.size();++joint){
        const auto node=rig.nodes[joint];
        const float opacity=pose.local[node].opacity;
        if(!std::isfinite(opacity)||opacity<0||opacity>1)
            throw std::invalid_argument("Pose node opacity must be in [0,1]");
        const int parent=parents[joint];
        pose.nodeWorldOpacities[node]=parent<0?opacity:opacity*pose.nodeWorldOpacities[rig.nodes[parent]];
        storeMatrix(models[joint],pose.nodeWorldMatrices[node]);
    }
}

void resolveGltfModels(const LoadedAsset& asset, AssetPose& pose) {
    using namespace ozz::math;
    const auto count=asset.nodes.size();
    std::vector<unsigned char> state(count);
    const auto calculate=[&](const auto& self,std::size_t index)->void {
        if(state.at(index)==2)return;
        if(state[index]==1)throw std::invalid_argument("Cyclic pose hierarchy");
        state[index]=1;
        const auto& source=asset.nodes[index];
        const auto& node=pose.local[index];
        if(!std::isfinite(node.opacity)||node.opacity<0||node.opacity>1)
            throw std::invalid_argument("Pose node opacity must be in [0,1]");
        // glTF can interleave parents, matrix-authored nodes and animated TRS.
        auto model=source.usesMatrix ? poseMatrix(source.localMatrix) : Float4x4::FromAffine(
            simd_float4::Load3PtrU(node.translation.data()),
            NormalizeSafe4(simd_float4::LoadPtrU(node.rotation.data()),simd_float4::w_axis()),
            simd_float4::Load3PtrU(node.scale.data()));
        float opacity=node.opacity;
        if(source.parent>=0){
            const auto parent=static_cast<std::size_t>(source.parent);
            self(self,parent);
            model=poseMatrix(pose.nodeWorldMatrices[parent])*model;
            opacity*=pose.nodeWorldOpacities[parent];
        }
        storeMatrix(model,pose.nodeWorldMatrices[index]);
        pose.nodeWorldOpacities[index]=opacity;
        state[index]=2;
    };
    for(std::size_t i=0;i<count;++i)calculate(calculate,i);
}

void resolvePose(const LoadedAsset& asset, AssetPose& pose) {
    pose.nodeWorldMatrices.resize(asset.nodes.size());
    pose.nodeWorldOpacities.resize(asset.nodes.size());
    if(asset.ozzSkeleton)resolveOzzModels(*asset.ozzSkeleton,pose);
    else resolveGltfModels(asset,pose);
    if(!asset.hasSkin){pose.jointMatrices=asset.jointMatrices;return;}
    pose.jointMatrices.resize(asset.jointNodes.size());
    for(std::size_t i=0;i<asset.jointNodes.size();++i)
        storeMatrix(poseMatrix(pose.nodeWorldMatrices.at(asset.jointNodes[i]))*
                    poseMatrix(asset.inverseBindMatrices.at(i)),pose.jointMatrices[i]);
}
}
void resolveAssetPose(const LoadedAsset& asset, AssetPose& pose) {
    if(pose.local.size()!=asset.nodes.size())throw std::invalid_argument("Pose skeleton mismatch");
    resolvePose(asset,pose);
}
AssetPose bindAnimationPose(const LoadedAsset& asset) {
    auto pose=localBindPose(asset);
    resolvePose(asset, pose);
    return pose;
}
PreparedAssetAnimations::PreparedAssetAnimations(const LoadedAsset& asset):source_(&asset),animations_(asset.animations){
    curves_.resize(animations_.size());
    for(std::size_t c=0;c<animations_.size();++c){
        auto& prepared=curves_[c];prepared.reserve(animations_[c].samplers.size());
        for(auto& sampler:animations_[c].samplers){
            if(sampler.curve.width)prepared.emplace_back(std::in_place,std::move(sampler.curve));
            else prepared.emplace_back(std::nullopt);
        }
    }
}
const AssetAnimation& PreparedAssetAnimations::animation(const LoadedAsset& asset,std::size_t index) const {
    if(source_!=&asset)throw std::invalid_argument("Prepared animation resource binding mismatch");
    if(index>=animations_.size())throw std::runtime_error("Animation index is out of range");
    return animations_[index];
}
AssetPose sampleLocalAnimationPose(const LoadedAsset& asset, std::size_t animationIndex, float time, bool loop,
                                 const PreparedAssetAnimations* prepared) {
    if (!prepared && animationIndex >= asset.animations.size()) throw std::runtime_error("Animation index is out of range");
    if (!std::isfinite(time)) throw std::invalid_argument("Animation time must be finite");
    auto pose = localBindPose(asset);
    const auto& animation = prepared ? prepared->animation(asset,animationIndex) : asset.animations[animationIndex];
    const float duration = animation.endTime - animation.startTime;
    const float sampleTime = duration > 1e-8F
        ? animation.startTime + (loop ? std::fmod(std::max(time, 0.0F), duration) : std::clamp(time, 0.0F, duration))
        : animation.startTime;
    const auto curveSample=[&](std::uint32_t samplerIndex){
        if(prepared){
            const auto& curve=prepared->curves_.at(animationIndex).at(samplerIndex);
            if(curve)return curve->sample(sampleTime);
        }
        return sampleCurve(animation.samplers.at(samplerIndex).curve,sampleTime);
    };
    for (const auto& channel : animation.channels) {
        const auto& sampler = animation.samplers.at(channel.samplerIndex);
        if(channel.path==AssetAnimationPath::Weights){pose.morphWeights.at(channel.nodeIndex)=curveSample(channel.samplerIndex);continue;}
        auto value = std::array<float,4>{};
        if(sampler.curve.width){
            const auto sampled=curveSample(channel.samplerIndex);
            const auto width=channel.path==AssetAnimationPath::Opacity?1U:channel.path==AssetAnimationPath::Rotation?4U:3U;
            if(sampled.size()!=width)throw std::invalid_argument("Curve width does not match animation channel");
            std::copy(sampled.begin(),sampled.end(),value.begin());
        }
        else {
            // Programmatic fixtures and in-memory importers supply packed keys.
            AnimationCurve curve;
            curve.times=sampler.inputTimes;
            curve.width=4;
            curve.rotation=channel.path==AssetAnimationPath::Rotation;
            if(sampler.interpolation==AssetAnimationInterpolation::Step)curve.interpolation=CurveInterpolation::Step;
            if(sampler.interpolation==AssetAnimationInterpolation::CubicSpline)curve.interpolation=CurveInterpolation::CubicSpline;
            for(const auto& key:sampler.outputValues)curve.values.insert(curve.values.end(),key.begin(),key.end());
            const auto sampled=sampleCurve(curve,sampleTime);
            std::copy_n(sampled.begin(),4,value.begin());
        }
        auto& node = pose.local.at(channel.nodeIndex);
        if (channel.path == AssetAnimationPath::Opacity) node.opacity=std::clamp(value[0],0.0F,1.0F);
        else if (channel.path == AssetAnimationPath::Rotation) node.rotation = value;
        else if (channel.path == AssetAnimationPath::Translation) std::copy_n(value.begin(), 3, node.translation.begin());
        else std::copy_n(value.begin(), 3, node.scale.begin());
    }
    return pose;
}
AssetPose sampleAnimationPose(const LoadedAsset& asset, std::size_t animationIndex, float time, bool loop,
                              const PreparedAssetAnimations* prepared) {
    auto pose = sampleLocalAnimationPose(asset, animationIndex, time, loop, prepared);
    resolvePose(asset, pose);
    return pose;
}
void sampleAnimation(const LoadedAsset& asset, std::size_t animationIndex, float time,
                     std::vector<std::array<float,16>>& jointMatrices) {
    jointMatrices = sampleAnimationPose(asset, animationIndex, time).jointMatrices;
}
