#include "assets/GltfImportInternal.hpp"

#include "assets/BrowRegions.hpp"
#include "scene/TransformParity.hpp"

#include <tiny_gltf.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <utility>

namespace azurerender::gltf {
namespace {

std::array<float,3> orthogonalTangentFallback(const std::array<float,3>& normal) {
    std::array<float,3> tangent=std::abs(normal[0])<.9F?std::array<float,3>{1,0,0}:std::array<float,3>{0,1,0};
    const float projection=tangent[0]*normal[0]+tangent[1]*normal[1]+tangent[2]*normal[2];
    for(unsigned i=0;i<3;++i)tangent[i]-=projection*normal[i];
    const float length=std::sqrt(tangent[0]*tangent[0]+tangent[1]*tangent[1]+tangent[2]*tangent[2]);
    if(!std::isfinite(length)||length<1e-8F)throw std::invalid_argument("Tangent fallback requires a finite normal");
    for(auto& value:tangent)value/=length;
    return tangent;
}

void transformVertex(AssetVertex& vertex, const Matrix4& transform, std::array<float,2>* directionLengths=nullptr) {
    const auto position = vertex.position;
    vertex.position = {
        static_cast<float>(
            transform[0] * position[0] + transform[4] * position[1]
            + transform[8] * position[2] + transform[12]),
        static_cast<float>(
            transform[1] * position[0] + transform[5] * position[1]
            + transform[9] * position[2] + transform[13]),
        static_cast<float>(
            transform[2] * position[0] + transform[6] * position[1]
            + transform[10] * position[2] + transform[14]),
    };

    const double a00 = transform[0];
    const double a01 = transform[4];
    const double a02 = transform[8];
    const double a10 = transform[1];
    const double a11 = transform[5];
    const double a12 = transform[9];
    const double a20 = transform[2];
    const double a21 = transform[6];
    const double a22 = transform[10];
    const double determinant =
        a00 * (a11 * a22 - a12 * a21)
        - a01 * (a10 * a22 - a12 * a20)
        + a02 * (a10 * a21 - a11 * a20);
    if (std::abs(determinant) < 1.0e-10) {
        throw std::runtime_error("glTF node has a non-invertible transform");
    }

    const auto normal = vertex.normal;
    const double nx =
        ((a11 * a22 - a12 * a21) * normal[0]
         + (a12 * a20 - a10 * a22) * normal[1]
         + (a10 * a21 - a11 * a20) * normal[2]) / determinant;
    const double ny =
        ((a02 * a21 - a01 * a22) * normal[0]
         + (a00 * a22 - a02 * a20) * normal[1]
         + (a01 * a20 - a00 * a21) * normal[2]) / determinant;
    const double nz =
        ((a01 * a12 - a02 * a11) * normal[0]
         + (a02 * a10 - a00 * a12) * normal[1]
         + (a00 * a11 - a01 * a10) * normal[2]) / determinant;
    const double length = std::sqrt(nx * nx + ny * ny + nz * nz);
    vertex.normal = {
        static_cast<float>(nx / length),
        static_cast<float>(ny / length),
        static_cast<float>(nz / length),
    };

    const auto tangent = vertex.tangent;
    double tx =
        a00 * tangent[0] + a01 * tangent[1] + a02 * tangent[2];
    double ty =
        a10 * tangent[0] + a11 * tangent[1] + a12 * tangent[2];
    double tz =
        a20 * tangent[0] + a21 * tangent[1] + a22 * tangent[2];
    const double tangentDotNormal =
        tx * vertex.normal[0] + ty * vertex.normal[1] + tz * vertex.normal[2];
    tx -= tangentDotNormal * vertex.normal[0];
    ty -= tangentDotNormal * vertex.normal[1];
    tz -= tangentDotNormal * vertex.normal[2];
    double tangentLength = std::sqrt(tx * tx + ty * ty + tz * tz);
    if(!std::isfinite(tangentLength)||tangentLength<1e-8) {
        const auto fallback=orthogonalTangentFallback(vertex.normal);
        tx=fallback[0];ty=fallback[1];tz=fallback[2];tangentLength=1;
    }
    if(directionLengths)*directionLengths={static_cast<float>(length),static_cast<float>(tangentLength)};
    vertex.tangent = {
        static_cast<float>(tx / tangentLength),
        static_cast<float>(ty / tangentLength),
        static_cast<float>(tz / tangentLength),
        tangent[3] * (determinant < 0.0 ? -1.0F : 1.0F),
    };
}

std::vector<std::array<float,4>> readVertexColors(const tinygltf::Model& model,
    const tinygltf::Primitive& primitive,std::size_t count) {
    const auto found=primitive.attributes.find("COLOR_0");if(found==primitive.attributes.end())return {};
    const auto fail=[](){throw std::invalid_argument("Invalid glTF COLOR_0 layout, range or storage");};
    const auto& accessor=model.accessors.at(static_cast<std::size_t>(found->second));
    const unsigned components=accessor.type==TINYGLTF_TYPE_VEC3?3:accessor.type==TINYGLTF_TYPE_VEC4?4:0;
    const bool floating=accessor.componentType==TINYGLTF_COMPONENT_TYPE_FLOAT;
    const unsigned bytes=floating?4:accessor.componentType==TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT?2:
        accessor.componentType==TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE?1:0;
    if(!components||!bytes||!count||accessor.count!=count||accessor.sparse.isSparse
        ||accessor.bufferView<0||accessor.normalized==floating)fail();
    const auto& view=model.bufferViews.at(static_cast<std::size_t>(accessor.bufferView));
    const auto& buffer=model.buffers.at(static_cast<std::size_t>(view.buffer));
    const auto stride=accessorStride(model,accessor);const std::size_t element=components*bytes;
    if(stride<element||accessor.byteOffset%bytes||view.byteOffset%bytes
        ||view.byteOffset>buffer.data.size()||view.byteLength>buffer.data.size()-view.byteOffset
        ||accessor.byteOffset>view.byteLength||element>view.byteLength-accessor.byteOffset
        ||count-1>(view.byteLength-accessor.byteOffset-element)/stride)fail();
    const auto* data=buffer.data.data()+view.byteOffset+accessor.byteOffset;
    std::vector<std::array<float,4>> result(count,{1,1,1,1});
    for(std::size_t i=0;i<count;++i)for(unsigned channel=0;channel<components;++channel) {
        const auto* input=data+i*stride+channel*bytes;float value=0;
        if(floating)std::memcpy(&value,input,4);
        else if(bytes==2){std::uint16_t raw=0;std::memcpy(&raw,input,2);value=static_cast<float>(raw)/65535.F;}
        else value=static_cast<float>(*input)/255.F;
        if(!std::isfinite(value)||value<0||value>1)fail();result[i][channel]=value;
    }
    return result;
}

void copyFloatAttribute(
    const tinygltf::Model& model,
    const tinygltf::Primitive& primitive,
    const char* name,
    const std::size_t componentCount,
    std::vector<AssetVertex>& vertices) {
    const auto attribute = primitive.attributes.find(name);
    if (attribute == primitive.attributes.end()) {
        return;
    }
    const auto& accessor = model.accessors.at(static_cast<std::size_t>(attribute->second));
    if (accessor.componentType != TINYGLTF_COMPONENT_TYPE_FLOAT
        || tinygltf::GetNumComponentsInType(static_cast<std::uint32_t>(accessor.type)) != static_cast<int>(componentCount)
        || accessor.count != vertices.size()) {
        throw std::runtime_error(std::string("Unsupported glTF attribute layout: ") + name);
    }

    const unsigned char* source = accessorData(model, accessor);
    const std::size_t stride = accessorStride(model, accessor);
    for (std::size_t index = 0; index < vertices.size(); ++index) {
        std::array<float, 4> values{};
        std::memcpy(values.data(), source + index * stride, componentCount * sizeof(float));
        for(std::size_t c=0;c<componentCount;++c)if(!std::isfinite(values[c]))throw std::invalid_argument("Vertex attribute must be finite");
        if (std::strcmp(name, "POSITION") == 0) {
            std::copy_n(values.begin(), componentCount, vertices[index].position.begin());
        } else if (std::strcmp(name, "NORMAL") == 0) {
            std::copy_n(values.begin(), componentCount, vertices[index].normal.begin());
        } else if (std::strcmp(name, "TANGENT") == 0) {
            std::copy_n(values.begin(), componentCount, vertices[index].tangent.begin());
        } else {
            std::copy_n(values.begin(), componentCount, vertices[index].texcoord.begin());
        }
    }
}

void generateTangents(
    std::vector<AssetVertex>& vertices,
    const std::vector<std::uint32_t>& indices) {
    std::vector<std::array<float, 3>> tangentSums(vertices.size());
    std::vector<std::array<float, 3>> bitangentSums(vertices.size());
    for (std::size_t triangle = 0; triangle + 2 < indices.size(); triangle += 3) {
        const std::uint32_t i0 = indices[triangle];
        const std::uint32_t i1 = indices[triangle + 1];
        const std::uint32_t i2 = indices[triangle + 2];
        const auto& p0 = vertices[i0].position;
        const auto& p1 = vertices[i1].position;
        const auto& p2 = vertices[i2].position;
        const auto& uv0 = vertices[i0].texcoord;
        const auto& uv1 = vertices[i1].texcoord;
        const auto& uv2 = vertices[i2].texcoord;
        const float edge1X = p1[0] - p0[0];
        const float edge1Y = p1[1] - p0[1];
        const float edge1Z = p1[2] - p0[2];
        const float edge2X = p2[0] - p0[0];
        const float edge2Y = p2[1] - p0[1];
        const float edge2Z = p2[2] - p0[2];
        const float deltaU1 = uv1[0] - uv0[0];
        const float deltaV1 = uv1[1] - uv0[1];
        const float deltaU2 = uv2[0] - uv0[0];
        const float deltaV2 = uv2[1] - uv0[1];
        const float denominator = deltaU1 * deltaV2 - deltaU2 * deltaV1;
        if (std::abs(denominator) < 1.0e-8F) {
            continue;
        }
        const float reciprocal = 1.0F / denominator;
        const std::array<float, 3> tangent = {
            (edge1X * deltaV2 - edge2X * deltaV1) * reciprocal,
            (edge1Y * deltaV2 - edge2Y * deltaV1) * reciprocal,
            (edge1Z * deltaV2 - edge2Z * deltaV1) * reciprocal,
        };
        const std::array<float, 3> bitangent = {
            (edge2X * deltaU1 - edge1X * deltaU2) * reciprocal,
            (edge2Y * deltaU1 - edge1Y * deltaU2) * reciprocal,
            (edge2Z * deltaU1 - edge1Z * deltaU2) * reciprocal,
        };
        for (const std::uint32_t vertexIndex : {i0, i1, i2}) {
            for (std::size_t component = 0; component < 3; ++component) {
                tangentSums[vertexIndex][component] += tangent[component];
                bitangentSums[vertexIndex][component] += bitangent[component];
            }
        }
    }

    for (std::size_t index = 0; index < vertices.size(); ++index) {
        const auto& normal = vertices[index].normal;
        auto tangent = tangentSums[index];
        const float projection =
            tangent[0] * normal[0] + tangent[1] * normal[1] + tangent[2] * normal[2];
        for (std::size_t component = 0; component < 3; ++component) {
            tangent[component] -= projection * normal[component];
        }
        const float length = std::sqrt(
            tangent[0] * tangent[0] + tangent[1] * tangent[1]
            + tangent[2] * tangent[2]);
        if (!std::isfinite(length)||length < 1.0e-8F) {
            const auto fallback=orthogonalTangentFallback(normal);
            vertices[index].tangent = {fallback[0],fallback[1],fallback[2],1.0F};
            continue;
        }
        for (float& component : tangent) {
            component /= length;
        }
        const std::array<float, 3> crossNormalTangent = {
            normal[1] * tangent[2] - normal[2] * tangent[1],
            normal[2] * tangent[0] - normal[0] * tangent[2],
            normal[0] * tangent[1] - normal[1] * tangent[0],
        };
        const auto& bitangent = bitangentSums[index];
        const float handedness =
            crossNormalTangent[0] * bitangent[0]
                + crossNormalTangent[1] * bitangent[1]
                + crossNormalTangent[2] * bitangent[2] < 0.0F
            ? -1.0F
            : 1.0F;
        vertices[index].tangent = {
            tangent[0], tangent[1], tangent[2], handedness};
    }
}

std::vector<std::uint32_t> readIndices(
    const tinygltf::Model& model,
    const tinygltf::Primitive& primitive,
    const std::size_t vertexCount) {
    if (primitive.indices < 0) {
        std::vector<std::uint32_t> sequential(vertexCount);
        for (std::size_t index = 0; index < vertexCount; ++index) {
            sequential[index] = static_cast<std::uint32_t>(index);
        }
        return sequential;
    }

    const auto& accessor = model.accessors.at(static_cast<std::size_t>(primitive.indices));
    const unsigned char* source = accessorData(model, accessor);
    const std::size_t stride = accessorStride(model, accessor);
    std::vector<std::uint32_t> result(accessor.count);
    for (std::size_t index = 0; index < accessor.count; ++index) {
        const unsigned char* element = source + index * stride;
        if (accessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE) {
            result[index] = *element;
        } else if (accessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT) {
            std::uint16_t value = 0;
            std::memcpy(&value, element, sizeof(value));
            result[index] = value;
        } else if (accessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT) {
            std::memcpy(&result[index], element, sizeof(result[index]));
        } else {
            throw std::runtime_error("Unsupported glTF index component type");
        }
    }
    return result;
}

void appendPrimitive(
    const tinygltf::Model& model,
    const tinygltf::Primitive& primitive,
    const Matrix4& transform,
    const bool skinned,
    const std::uint32_t fallbackMaterial,
    const std::uint32_t nodeIndex,
    const int rigidJoint,
    LoadedAsset& asset) {
    if (primitive.mode != TINYGLTF_MODE_TRIANGLES) {
        throw std::runtime_error("Only triangle-list glTF primitives are supported");
    }
    constexpr std::size_t kSupportedMorphTargetCount = kMorphTargetBudget;
    if (primitive.targets.size() > kSupportedMorphTargetCount) {
        throw std::runtime_error(
            "glTF primitive has "
            + std::to_string(primitive.targets.size())
            + " Morph targets; this renderer supports at most "
            + std::to_string(kSupportedMorphTargetCount));
    }
    const auto position = primitive.attributes.find("POSITION");
    if (position == primitive.attributes.end()) {
        throw std::runtime_error("glTF primitive has no POSITION attribute");
    }

    const auto& positionAccessor =
        model.accessors.at(static_cast<std::size_t>(position->second));
    std::vector<AssetVertex> vertices(positionAccessor.count);
    copyFloatAttribute(model, primitive, "POSITION", 3, vertices);
    copyFloatAttribute(model, primitive, "NORMAL", 3, vertices);
    copyFloatAttribute(model, primitive, "TANGENT", 4, vertices);
    copyFloatAttribute(model, primitive, "TEXCOORD_0", 2, vertices);
    const auto vertexColors=readVertexColors(model,primitive,vertices.size());
    const auto secondary=primitive.attributes.find("TEXCOORD_1");
    std::vector<std::array<float,2>> texcoord1;
    if(secondary!=primitive.attributes.end()) {
        const auto& accessor=model.accessors.at(static_cast<std::size_t>(secondary->second));
        if(accessor.componentType!=TINYGLTF_COMPONENT_TYPE_FLOAT||accessor.type!=TINYGLTF_TYPE_VEC2
            ||accessor.count!=vertices.size())throw std::invalid_argument("Unsupported glTF TEXCOORD_1 layout");
        texcoord1.resize(vertices.size());const auto* data=accessorData(model,accessor);
        const auto stride=accessorStride(model,accessor);
        for(std::size_t i=0;i<texcoord1.size();++i) {
            std::memcpy(texcoord1[i].data(),data+i*stride,2*sizeof(float));
            for(float value:texcoord1[i])if(!std::isfinite(value))throw std::invalid_argument("TEXCOORD_1 must be finite");
        }
    }
    if(azurerender::gltf::surfaceUvSet(model,primitive.material)==1) {
        if(texcoord1.empty())throw std::runtime_error("Surface texture requires missing TEXCOORD_1");
        for(std::size_t i=0;i<vertices.size();++i)vertices[i].texcoord=texcoord1[i];
    }
    readVertexDeformation(model, primitive, vertices, asset);
    std::vector<std::uint32_t> indices = readIndices(model, primitive, vertices.size());
    if (primitive.attributes.find("TANGENT") == primitive.attributes.end()) {
        generateTangents(vertices, indices);
    }
    std::vector<std::array<float,2>> directionLengths(vertices.size(),{1,1});
    if (!skinned) {
        for (std::size_t i=0;i<vertices.size();++i) {
            transformVertex(vertices[i], transform, &directionLengths[i]);
            if(rigidJoint>=0) {
                vertices[i].joints={static_cast<std::uint32_t>(rigidJoint),0,0,0};
                vertices[i].weights={1,0,0,0};
            }
        }
        if (azurerender::scene::mirroredTransform(transform)) {
            for (std::size_t i=0; i+2<indices.size(); i+=3)
                std::swap(indices[i+1],indices[i+2]);
        }
    } else {
        for (const AssetVertex& vertex : vertices) {
            for (const std::uint32_t joint : vertex.joints) {
                if (joint >= model.skins.at(0).joints.size()) {
                    throw std::runtime_error(
                        "JOINTS_0 index exceeds the glTF skin joint count");
                }
            }
        }
    }

    const std::uint32_t baseVertex = static_cast<std::uint32_t>(asset.vertices.size());
    for (auto& index : indices) {
        index += baseVertex;
    }

    AssetPrimitive draw{};
    draw.firstIndex = static_cast<std::uint32_t>(asset.indices.size());
    draw.indexCount = static_cast<std::uint32_t>(indices.size());
    draw.materialIndex = primitive.material >= 0
        ? static_cast<std::uint32_t>(primitive.material)
        : fallbackMaterial;
    draw.nodeIndex = nodeIndex;
    draw.hasTexcoord1=!texcoord1.empty();
    if (primitive.extras.IsObject() && primitive.extras.Has("azureCastShadows")) {
        const auto& flag = primitive.extras.Get("azureCastShadows");
        if (!flag.IsBool()) throw std::invalid_argument("azureCastShadows requires a boolean");
        draw.castsShadows = flag.Get<bool>();
    }
    if (primitive.material >= 0) {
        const auto& extras = model.materials.at(primitive.material).extras;
        if (extras.IsObject() && extras.Has("azureLightmap") && (skinned || rigidJoint >= 0 || !primitive.targets.empty()))
            throw std::invalid_argument("azureLightmap requires a static, non-morphing primitive");
    }
    if(!vertexColors.empty()||!asset.vertexColors.empty()) {
        asset.vertexColors.resize(baseVertex+vertices.size(),{1,1,1,1});
        if(!vertexColors.empty())std::copy(vertexColors.begin(),vertexColors.end(),asset.vertexColors.begin()+baseVertex);
    }
    if(!texcoord1.empty()||!asset.texcoord1.empty()) {
        asset.texcoord1.resize(baseVertex+vertices.size());
        if(!texcoord1.empty())std::copy(texcoord1.begin(),texcoord1.end(),asset.texcoord1.begin()+baseVertex);
    }
    std::array<float, 3> primitiveMin{};
    std::array<float, 3> primitiveMax{};
    primitiveMin.fill(std::numeric_limits<float>::max());
    primitiveMax.fill(std::numeric_limits<float>::lowest());
    for (const AssetVertex& vertex : vertices) {
        for (std::size_t component = 0; component < 3; ++component) {
            primitiveMin[component] =
                std::min(primitiveMin[component], vertex.position[component]);
            primitiveMax[component] =
                std::max(primitiveMax[component], vertex.position[component]);
        }
    }
    for (std::size_t component = 0; component < 3; ++component) {
        draw.center[component] =
            (primitiveMin[component] + primitiveMax[component]) * 0.5F;
    }
    if (!primitive.targets.empty()) {
        appendMorphRange(model, primitive, nodeIndex, baseVertex, transform, skinned, directionLengths, asset);
    }
    asset.vertices.insert(asset.vertices.end(), vertices.begin(), vertices.end());
    asset.indices.insert(asset.indices.end(), indices.begin(), indices.end());
    asset.primitives.push_back(draw);
}

void visitNode(
    const tinygltf::Model& model,
    const int nodeIndex,
    const Matrix4& parentTransform,
    const std::uint32_t fallbackMaterial,
    const std::vector<int>& rigidJoints,
    LoadedAsset& asset) {
    const auto& node = model.nodes.at(static_cast<std::size_t>(nodeIndex));
    const Matrix4 worldTransform = multiply(parentTransform, nodeTransform(node));
    if (node.mesh >= 0) {
        const bool skinned = node.skin >= 0;
        if (skinned && node.skin != 0) {
            throw std::runtime_error(
                "The current renderer supports only glTF skin index 0");
        }
        const auto& mesh = model.meshes.at(static_cast<std::size_t>(node.mesh));
        for (const auto& primitive : mesh.primitives) {
            appendPrimitive(
                model,
                primitive,
                worldTransform,
                skinned,
                fallbackMaterial,
                static_cast<std::uint32_t>(nodeIndex),
                rigidJoints.at(static_cast<std::size_t>(nodeIndex)),
                asset);
        }
    }
    for (const int child : node.children) {
        visitNode(model, child, worldTransform, fallbackMaterial, rigidJoints, asset);
    }
}

} // namespace

void appendGeometry(const tinygltf::Model& model, std::uint32_t fallbackMaterial,
                    const std::vector<int>& rigidJoints, LoadedAsset& asset) {
    if (!model.scenes.empty()) {
        const int sceneIndex = model.defaultScene >= 0 ? model.defaultScene : 0;
        const auto& scene = model.scenes.at(static_cast<std::size_t>(sceneIndex));
        for (const int node : scene.nodes) {
            visitNode(model, node, identityMatrix(), fallbackMaterial, rigidJoints, asset);
        }
    } else {
        for (std::size_t index = 0; index < model.nodes.size(); ++index) {
            if (model.nodes[index].mesh >= 0) {
                visitNode(
                    model,
                    static_cast<int>(index),
                    identityMatrix(),
                    fallbackMaterial,
                    rigidJoints,
                    asset);
            }
        }
    }

    if (asset.primitives.empty()) {
        throw std::runtime_error("glTF scene contains no triangle mesh primitive");
    }
    azurerender::prepareBrowRegions(asset);
    asset.boundsMin.fill(std::numeric_limits<float>::max());
    asset.boundsMax.fill(std::numeric_limits<float>::lowest());
    for (const auto& vertex : asset.vertices) {
        for (std::size_t component = 0; component < 3; ++component) {
            asset.boundsMin[component] =
                std::min(asset.boundsMin[component], vertex.position[component]);
            asset.boundsMax[component] =
                std::max(asset.boundsMax[component], vertex.position[component]);
        }
    }
}

} // namespace azurerender::gltf
