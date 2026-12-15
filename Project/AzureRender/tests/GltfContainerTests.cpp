#include "assets/GltfLoader.hpp"

#include <nlohmann/json.hpp>

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Json = nlohmann::json;
namespace fs = std::filesystem;

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

template<class Operation>
void rejects(Operation operation, const char* expected) {
    try { operation(); }
    catch (const std::exception& error) {
        if (std::string(error.what()).find(expected) != std::string::npos) return;
        throw;
    }
    throw std::runtime_error(expected);
}

// The first float of each record is padding. Sparse replacements change vertices 1 and 2.
Json triangle() {
    return Json::parse(R"({
      "asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
      "nodes":[{"mesh":0}],"meshes":[{"primitives":[{"mode":4,"attributes":{"POSITION":0},"material":0}]}],
      "materials":[{"name":"triangle"}],"buffers":[{"byteLength":76}],
      "bufferViews":[{"buffer":0,"byteLength":48,"byteStride":16},
                     {"buffer":0,"byteOffset":48,"byteLength":2},
                     {"buffer":0,"byteOffset":52,"byteLength":24}],
      "accessors":[{"bufferView":0,"byteOffset":4,"componentType":5126,"count":3,"type":"VEC3",
                    "sparse":{"count":2,"indices":{"bufferView":1,"componentType":5121},
                              "values":{"bufferView":2}}}]
    })");
}

std::string payload() {
    const std::array<float,12> records{42,0,0,0,42,1,0,0,42,0,1,0};
    const std::array<float,6> replacements{2,0,0,0,3,0};
    std::string bytes(reinterpret_cast<const char*>(records.data()),48);
    bytes.append("\1\2\0\0",4);
    bytes.append(reinterpret_cast<const char*>(replacements.data()),24);
    return bytes;
}

std::string binary(const Json& doc, const std::string& bytes = payload()) {
    auto text = doc.dump();
    while (text.size() % 4 != 0) text.push_back(' ');
    std::string result;
    const auto word = [&](std::uint32_t value) {
        for (unsigned shift = 0; shift < 32; shift += 8)
            result.push_back(static_cast<char>((value >> shift) & 255U));
    };
    word(0x46546c67); word(2); word(static_cast<std::uint32_t>(28 + text.size() + bytes.size()));
    word(static_cast<std::uint32_t>(text.size())); word(0x4e4f534a); result += text;
    word(static_cast<std::uint32_t>(bytes.size())); word(0x004e4942); result += bytes;
    return result;
}

void verify(const LoadedAsset& asset, float x = 2, float y = 3) {
    require(asset.vertices.size() == 3 && asset.indices == std::vector<std::uint32_t>{0,1,2}, "Triangle order");
    require(asset.vertices[0].position == std::array<float,3>{0,0,0}
            && asset.vertices[1].position == std::array<float,3>{x,0,0}
            && asset.vertices[2].position == std::array<float,3>{0,y,0}, "Interleaved positions");
    require(asset.boundsMax == std::array<float,3>{x,y,0}, "Bounds after sparse expansion");
    require(asset.materials.size() == 2 && asset.materials[0].name == "triangle"
            && asset.primitives.at(0).materialIndex == 0, "Material binding");
}

void writeFile(const fs::path& path, const std::string& bytes) {
    std::ofstream output(path,std::ios::binary);
    output.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
    output.close();
    require(bool(output), "Write container fixture");
}

void sources() {
    const auto directory = fs::temp_directory_path() /
        ("gltf-container-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    require(fs::create_directory(directory), "Isolated fixture directory");
    auto doc = triangle();
    const auto glb = binary(doc);
    verify(loadEmbeddedGltfAsset(glb,true));
    writeFile(directory/"triangle.GLB",glb);
    bool contained = false;
    verify(loadGltfAsset((directory/"triangle.GLB").u8string(),contained));
    require(contained, "Binary container provenance");

    doc["buffers"][0]["uri"] = "geometry.bin";
    writeFile(directory/"geometry.bin",payload());
    writeFile(directory/"external.gltf",doc.dump());
    verify(loadGltfAsset((directory/"external.gltf").u8string(),contained));
    require(!contained, "External buffer provenance");
    rejects([&]{ (void)loadEmbeddedGltfAsset(doc.dump()); }, "require embedded buffers and images");
    rejects([&]{ (void)loadEmbeddedGltfMaterials(doc.dump()); }, "require embedded buffers and images");

    doc["buffers"][0]["uri"] = "data:application/octet-stream;base64,"
        "AAAoQgAAAAAAAAAAAAAAAAAAKEIAAIA/AAAAAAAAAAAAAChCAAAAAAAAgD8AAAAAAQIAAAAAAEAAAAAAAAAAAAAAAAAAAEBAAAAAAA==";
    verify(loadEmbeddedGltfAsset(doc.dump()));
    writeFile(directory/"embedded.gltf",doc.dump());
    verify(loadGltfAsset((directory/"embedded.gltf").u8string(),contained));
    require(contained, "Inline buffer provenance");
    const auto table = loadEmbeddedGltfMaterials(glb,true);
    require(table.size() == 1 && table[0].name == "triangle", "Material-only GLB");
    const std::string empty = R"({"asset":{"version":"2.0"},"materials":[{"name":"only"}]})";
    require(loadEmbeddedGltfMaterials(empty).at(0).name == "only", "Material-only JSON");
    rejects([&]{ (void)loadEmbeddedGltfAsset(empty); }, "no triangle mesh primitive");
    for (const auto* name : {"triangle.GLB","geometry.bin","external.gltf","embedded.gltf"})
        fs::remove(directory/name);
    fs::remove(directory);
}

void accessors() {
    auto doc = triangle();
    doc["accessors"][0].erase("sparse");
    verify(loadEmbeddedGltfAsset(binary(doc),true),1,1);
    doc = triangle();
    doc["accessors"][0].erase("bufferView");
    doc["accessors"][0].erase("byteOffset");
    verify(loadEmbeddedGltfAsset(binary(doc),true));

    const auto invalid = [](const Json& graph, const char* expected) {
        rejects([&]{ (void)loadEmbeddedGltfAsset(binary(graph),true); },expected);
    };
    doc = triangle();
    doc["bufferViews"][0]["byteLength"] = 47;
    invalid(doc,"Accessor exceeds its buffer view");
    doc = triangle();
    doc["bufferViews"][2]["byteLength"] = 25;
    invalid(doc,"Buffer view exceeds its buffer");
    doc = triangle();
    doc["accessors"][0]["count"] = 50000000;
    invalid(doc,"Accessor exceeds decoded size budget");
    for (const char index : {'\1','\3'}) {
        auto bytes = payload();
        bytes[49] = index;
        rejects([&]{ (void)loadEmbeddedGltfAsset(binary(triangle(),bytes),true); },
                "Sparse indices must be increasing and in range");
    }
    const auto truncated = binary(triangle()).substr(0,16);
    rejects([&]{ (void)loadEmbeddedGltfAsset(truncated,true); }, "Invalid embedded model candidate");
    rejects([]{ (void)loadEmbeddedGltfAsset(""); }, "source exceeds byte budget");
}

} // namespace

int main() {
    try {
        sources();
        accessors();
        std::cout << "vertices=3 order=0,1,2 sparseBounds=2,3,0 directBounds=1,1,0 material=triangle\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
