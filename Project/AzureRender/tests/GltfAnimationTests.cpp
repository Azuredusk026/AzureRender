#include "assets/GltfLoader.hpp"

#include <nlohmann/json.hpp>
#include <ozz/animation/offline/raw_skeleton.h>
#include <ozz/animation/offline/skeleton_builder.h>
#include <ozz/animation/runtime/skeleton.h>
#include <ozz/base/io/archive.h>
#include <ozz/base/io/stream.h>

#include <array>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Json = nlohmann::json;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

template<class Operation>
void rejects(Operation operation, const char* expected) {
    try { operation(); }
    catch (const std::exception& e) {
        if (std::string(e.what()).find(expected) != std::string::npos) return;
        throw;
    }
    throw std::runtime_error(expected);
}

std::string skeletonBytes() {
    using namespace ozz::animation::offline;
    RawSkeleton raw;
    raw.roots.resize(2);
    raw.roots[0].name = "1/root";
    raw.roots[0].children.resize(1);
    raw.roots[0].children[0].name = "0/child";
    raw.roots[1].name = "2/mesh";
    const auto skeleton = SkeletonBuilder{}(raw);
    check(bool(skeleton), "Build test skeleton");
    ozz::io::MemoryStream stream;
    {
        ozz::io::OArchive archive(&stream);
        archive << *skeleton;
    }
    std::string bytes(stream.Size(), '\0');
    check(stream.Seek(0, ozz::io::Stream::kSet) == 0 && stream.Read(bytes.data(), bytes.size()) == bytes.size(),
          "Read test skeleton");
    return bytes;
}

void word(std::string& bytes, std::uint32_t value) {
    for (unsigned shift = 0; shift < 32; shift += 8)
        bytes.push_back(static_cast<char>((value >> shift) & 255U));
}

struct Rig {
    Json doc = Json::parse(R"({
        "asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[1,2]}],
        "nodes":[{"name":"child","translation":[0,3,0]},
                 {"name":"root","children":[0],"translation":[2,0,0]},
                 {"name":"mesh","mesh":0,"skin":0,"weights":[0.25]}],
        "skins":[{"joints":[0,1],"inverseBindMatrices":2}],
        "meshes":[{"weights":[0.5],"primitives":[{"mode":4,
           "attributes":{"POSITION":0,"JOINTS_0":6,"WEIGHTS_0":7},"targets":[{"POSITION":1}]}]}],
        "animations":[{"name":"lift","samplers":[{"input":3,"output":4},{"input":3,"output":5}],
           "channels":[{"sampler":0,"target":{"node":0,"path":"translation"}},
                       {"sampler":1,"target":{"node":2,"path":"weights"}}]}]
    })");
    std::string binary;

    void view(const std::string& bytes) {
        while (binary.size() % 4) binary.push_back('\0');
        doc["bufferViews"].push_back({{"buffer",0},{"byteOffset",binary.size()},{"byteLength",bytes.size()}});
        binary += bytes;
    }

    template<class T, std::size_t N>
    void add(const std::array<T,N>& data, int type, const char* shape, int count) {
        view(std::string(reinterpret_cast<const char*>(data.data()), sizeof(T) * N));
        doc["accessors"].push_back({{"bufferView",doc["bufferViews"].size()-1},
                                  {"componentType",type},{"type",shape},{"count",count}});
    }

    explicit Rig(bool ozz) {
        add(std::array<float,9>{0,0,0,1,0,0,0,1,0},5126,"VEC3",3);
        add(std::array<float,9>{0,0,1,0,0,0,0,0,0},5126,"VEC3",3);
        add(std::array<float,32>{1,0,0,0,0,1,0,0,0,0,1,0,-2,-3,0,1,
                                 1,0,0,0,0,1,0,0,0,0,1,0,-2,0,0,1},5126,"MAT4",2);
        add(std::array<float,2>{2,4},5126,"SCALAR",2);
        add(std::array<float,6>{0,3,0,0,7,0},5126,"VEC3",2);
        add(std::array<float,2>{0,1},5126,"SCALAR",2);
        add(std::array<std::uint8_t,12>{0,1,0,0,0,1,0,0,1,0,0,0},5121,"VEC4",3);
        add(std::array<float,12>{1,3,0,0,1,0,0,0,1,0,0,0},5126,"VEC4",3);
        if (ozz) {
            doc["extensionsUsed"] = Json::array({"AZURE_ozz_skeleton"});
            doc["extensions"]["AZURE_ozz_skeleton"]["bufferView"] = doc["bufferViews"].size();
            view(skeletonBytes());
        }
    }

    LoadedAsset load() {
        doc["buffers"] = Json::array({{{"byteLength",binary.size()}}});
        auto text = doc.dump();
        while (text.size() % 4) text.push_back(' ');
        auto data = binary;
        while (data.size() % 4) data.push_back('\0');
        std::string glb;
        word(glb,0x46546c67); word(glb,2);
        word(glb,static_cast<std::uint32_t>(28 + text.size() + data.size()));
        word(glb,static_cast<std::uint32_t>(text.size())); word(glb,0x4e4f534a); glb += text;
        word(glb,static_cast<std::uint32_t>(data.size())); word(glb,0x004e4942); glb += data;
        return loadEmbeddedGltfAsset(glb,true);
    }
};

void verifyPose(const LoadedAsset& asset, bool ozz) {
    check(bool(asset.ozzSkeleton) == ozz && asset.hasSkin, "Skeleton path");
    check(asset.jointNodes == std::vector<std::uint32_t>{0,1}, "Skin palette order");
    check(asset.inverseBindMatrices.at(0)[13] == -3 && asset.inverseBindMatrices.at(1)[12] == -2,
          "Inverse bind order");
    check(asset.vertices.at(0).weights == std::array<float,4>{0.25F,0.75F,0,0}, "Joint normalization");
    check(asset.morphTargetCount == 1 && asset.vertices.at(0).morph0[2] == 1, "Morph position");
    const auto bind = bindAnimationPose(asset);
    check(bind.nodeWorldMatrices.at(0)[12] == 2 && bind.nodeWorldMatrices.at(0)[13] == 3
          && bind.jointMatrices.at(0)[13] == 0 && bind.morphWeights.at(2).at(0) == 0.25F,
          "Bind pose and node weight override");
    const PreparedAssetAnimations prepared(asset);
    for (bool loop : {false,true}) {
        for (float time : {-1.0F,0.0F,0.5F,1.0F,2.0F,2.5F}) {
            const float phase = time < 0 ? 0 : time < 2 ? time : loop ? time - 2 : 2;
            const auto pose = sampleAnimationPose(asset,0,time,loop);
            const auto cached = sampleAnimationPose(asset,0,time,loop,&prepared);
            check(pose.jointMatrices == cached.jointMatrices && pose.nodeWorldMatrices == cached.nodeWorldMatrices
                  && pose.morphWeights == cached.morphWeights, "Prepared pose");
            check(pose.jointMatrices.at(0)[13] == 2 * phase && pose.morphWeights.at(2).at(0) == phase / 2,
                  "Interpolation and loop boundary");
            std::cout << ozz << ' ' << loop << ' ' << time << ' ' << pose.jointMatrices[0][13]
                      << ' ' << pose.morphWeights[2][0] << '\n';
        }
    }
    auto copy = asset;
    rejects([&]{ (void)sampleAnimationPose(copy,0,0,true,&prepared); }, "binding mismatch");
    rejects([&]{ (void)sampleAnimationPose(asset,1,0,true,&prepared); }, "out of range");
    rejects([&]{ (void)sampleAnimationPose(asset,0,std::numeric_limits<float>::infinity()); }, "finite");
    auto wrong = bind;
    wrong.local.pop_back();
    rejects([&]{ resolveAssetPose(asset,wrong); }, "skeleton mismatch");
}

void verifyChannels() {
    Rig fixture(false);
    auto& clip = fixture.doc["animations"][0];
    clip["samplers"][0]["interpolation"] = "STEP";
    const auto stepped = fixture.load();
    check(sampleAnimationPose(stepped,0,1).jointMatrices.at(0)[13] == 0, "Step sampling");
    clip["channels"] = Json::array();
    clip["samplers"] = Json::array();
    const auto empty = fixture.load();
    check(empty.animations.at(0).startTime == 0 && empty.animations[0].endTime == 0
          && sampleAnimationPose(empty,0,1).jointMatrices == bindAnimationPose(empty).jointMatrices,
          "Empty channel interval");
    auto& root = fixture.doc["nodes"][1];
    root.erase("translation");
    root["matrix"] = {1,0,0,0,0,1,0,0,0,0,1,0,5,0,0,1};
    const auto matrix = fixture.load();
    auto pose = bindAnimationPose(matrix);
    pose.local.at(1).translation[0] = 100;
    resolveAssetPose(matrix,pose);
    check(pose.nodeWorldMatrices.at(0)[12] == 5 && pose.jointMatrices.at(0)[12] == 3, "Matrix node");
    Rig invalid(true);
    invalid.doc["nodes"][0]["name"] = "other";
    rejects([&]{ (void)invalid.load(); }, "Invalid AZURE_ozz_skeleton");
    Rig weights(false);
    weights.doc["nodes"][2]["weights"] = {1,0};
    rejects([&]{ (void)weights.load(); }, "Morph default weight count mismatch");
    Rig inverse(false);
    inverse.doc["skins"][0]["inverseBindMatrices"] = 0;
    rejects([&]{ (void)inverse.load(); }, "inverse bind matrix accessor");
}
} // namespace

int main() {
    try {
        verifyPose(Rig(false).load(),false);
        verifyPose(Rig(true).load(),true);
        verifyChannels();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
