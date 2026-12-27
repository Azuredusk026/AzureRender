#include "assets/GltfLoader.hpp"

#include <nlohmann/json.hpp>

#include <array>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Json = nlohmann::json;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void word(std::string& out, std::uint32_t value) {
    for (unsigned shift = 0; shift < 32; shift += 8)
        out.push_back(static_cast<char>((value >> shift) & 255U));
}

// Three positions, normals and UVs followed by optional indices and animation.
struct Triangle {
    Json doc = Json::parse(R"({
        "asset":{"version":"2.0"},
        "meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1,"TEXCOORD_0":2},"mode":4}]}],
        "materials":[{"name":"authored"}],"nodes":[{"mesh":0}],
        "scenes":[{"nodes":[0]}],"scene":0
    })");
    std::string bytes;

    template<class T, std::size_t N>
    void stream(const std::array<T,N>& values, int component, const char* shape, int count) {
        while (bytes.size() % 4) bytes.push_back('\0');
        const auto view = doc["bufferViews"].size();
        const auto size = sizeof(T) * N;
        doc["bufferViews"].push_back({{"buffer",0},{"byteOffset",bytes.size()},{"byteLength",size}});
        doc["accessors"].push_back({{"bufferView",view},{"componentType",component},{"type",shape},{"count",count}});
        bytes.append(reinterpret_cast<const char*>(values.data()), size);
    }

    explicit Triangle(unsigned width = 0, float u = 1, float size = 1) {
        stream(std::array<float,9>{0,0,0,size,0,0,0,size,0},5126,"VEC3",3);
        stream(std::array<float,9>{0,0,1,0,0,1,0,0,1},5126,"VEC3",3);
        stream(std::array<float,6>{0,0,u,0,0,1},5126,"VEC2",3);
        if (width == 1) stream(std::array<std::uint8_t,3>{1,2,0},5121,"SCALAR",3);
        if (width == 2) stream(std::array<std::uint16_t,3>{1,2,0},5123,"SCALAR",3);
        if (width == 4) stream(std::array<std::uint32_t,3>{1,2,0},5125,"SCALAR",3);
        if (width) primitive()["indices"] = 3;
    }

    Json& primitive() { return doc["meshes"][0]["primitives"][0]; }

    LoadedAsset load() {
        doc["buffers"] = Json::array({{{"byteLength",bytes.size()}}});
        auto json = doc.dump();
        while (json.size() % 4) json.push_back(' ');
        auto bin = bytes;
        while (bin.size() % 4) bin.push_back('\0');
        std::string glb;
        word(glb, 0x46546c67); word(glb, 2);
        word(glb, static_cast<std::uint32_t>(28 + json.size() + bin.size()));
        word(glb, static_cast<std::uint32_t>(json.size())); word(glb, 0x4e4f534a); glb += json;
        word(glb, static_cast<std::uint32_t>(bin.size())); word(glb, 0x004e4942); glb += bin;
        return loadEmbeddedGltfAsset(glb, true);
    }
};

void indicesAndTangents() {
    for (unsigned width : {0U,1U,2U,4U}) {
        const auto asset = Triangle(width).load();
        const auto order = width ? std::vector<std::uint32_t>{1,2,0} : std::vector<std::uint32_t>{0,1,2};
        require(asset.indices == order, "Triangle index order");
        require(asset.materials.size() == 2 && asset.primitives.at(0).materialIndex == 1, "Fallback material");
        require(asset.vertices.at(0).tangent == std::array<float,4>{1,0,0,1}, "Tangent basis");
    }
    const auto mirrored = Triangle(2,-1).load();
    require(mirrored.vertices.at(1).tangent == std::array<float,4>{-1,0,0,-1}, "Mirrored UV orientation");
    for (const auto& asset : {Triangle(0,0).load(),Triangle(0,1,0).load()})
        for (const auto& vertex : asset.vertices)
            require(vertex.tangent == std::array<float,4>{1,0,0,1}, "Degenerate tangent fallback");
}

void rigidNodes() {
    Triangle t;
    t.doc["nodes"] = Json::parse(R"([{"translation":[1,0,0],"children":[1]},
        {"mesh":0,"scale":[-2,1,1]},{"mesh":0,"translation":[3,0,0]}])");
    t.doc["scenes"][0]["nodes"] = {2,0};
    t.primitive()["material"] = 0;
    t.stream(std::array<float,2>{0,1},5126,"SCALAR",2);
    t.stream(std::array<float,6>{3,0,0,4,0,0},5126,"VEC3",2);
    t.doc["animations"] = Json::parse(R"([{"samplers":[{"input":3,"output":4}],
        "channels":[{"sampler":0,"target":{"node":2,"path":"translation"}}]}])");
    const auto asset = t.load();
    require(asset.primitives.size() == 2 && asset.primitives[0].nodeIndex == 2
            && asset.primitives[1].nodeIndex == 1, "Depth-first scene order");
    require(asset.primitives[1].materialIndex == 0, "Explicit material");
    require(asset.indices == std::vector<std::uint32_t>{0,1,2,3,5,4}, "Mirrored winding");
    require(asset.jointNodes == std::vector<std::uint32_t>{1,2} && asset.vertices.at(0).joints[0] == 1
            && asset.vertices.at(3).joints[0] == 0, "Rigid palette order");
    require(asset.vertices.at(4).tangent == std::array<float,4>{-1,0,0,-1}, "Mirrored node basis");
    require(asset.boundsMin == std::array<float,3>{-1,0,0} && asset.boundsMax == std::array<float,3>{4,1,0},
            "World bounds and inherited transform");
}

void rejects(Triangle& t, const char* expected) {
    try { (void)t.load(); }
    catch (const std::exception& error) {
        if (std::string(error.what()).find(expected) != std::string::npos) return;
        throw;
    }
    throw std::runtime_error(expected);
}

void lightmap() {
    Triangle triangle;
    triangle.primitive()["material"] = 0;
    triangle.doc["images"] = Json::array({{{"uri","data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAQAAAAECAIAAAAmkwkpAAAAGElEQVR4nGOU1AhVY+CCIBYGSQY4wM0BAD7MAX8S089lAAAAAElFTkSuQmCC"}}});
    triangle.doc["textures"] = Json::array({{{"source",0}}});
    auto& surface = triangle.doc["materials"][0];
    auto& map = surface["extras"]["azureLightmap"];
    map = {{"schemaVersion",1},{"texture",0},{"scaleOffset",{.5,.75,.25,.15}},{"intensity",0}};
    rejects(triangle,"TEXCOORD_1");
    triangle.stream(std::array<float,6>{0,1,1,0,.5F,.5F},5126,"VEC2",3);
    triangle.primitive()["attributes"]["TEXCOORD_1"] = 3;
    const auto asset = triangle.load();
    const auto& m = asset.materials.front();
    require(m.lightmap && m.lightmap->intensity == 0 && m.lightmap->scaleOffset[1] == .75F &&
        m.textureSettings[4].colorSpace == "linear" && m.textureSettings[4].wrapV == "clamp" &&
        m.styleMaskWidth == 4 && m.styleMaskHeight == 4 && m.styleMaskPixels.size() == 64, "Linear bake binding");
    require(m.styleMaskPixels[0] == 25 && m.styleMaskPixels[12] == 139 && m.styleMaskPixels[49] == 115,
            "Linear atlas gradient must preserve RGB bytes and orientation");
    require(asset.vertices.at(0).texcoord[1] == 0 && asset.texcoord1.at(0)[1] == 1,"Independent UV streams");
    auto translucent = triangle;
    translucent.doc["materials"][0]["alphaMode"] = "BLEND";
    const auto blended = translucent.load();
    require(blended.materials[0].alphaMode == AssetAlphaMode::Blend && blended.materials[0].lightmap &&
            blended.materials[0].styleMaskPixels == m.styleMaskPixels, "Blended static bake preserves alpha and RGB");
    translucent.doc["materials"][0]["alphaMode"] = "MASK";
    rejects(translucent, "azureLightmap");
    for (const auto& [key, value] : std::vector<std::pair<std::string,Json>>{
        {"schemaVersion",2},{"texture",1},{"scaleOffset",{1,2}},{"scaleOffset",{1,1,0,1}},{"intensity",-1}}) {
        auto invalid = triangle;
        invalid.doc["materials"][0]["extras"]["azureLightmap"][key] = value;
        rejects(invalid,"azureLightmap");
    }
    surface["occlusionTexture"] = {{"index",0}};
    rejects(triangle,"style mask");
}
} // namespace

int main() {
    try {
        indicesAndTangents();
        lightmap();
        rigidNodes();
        Triangle t;
        t.primitive()["mode"] = 1;
        rejects(t, "triangle-list");
        t.primitive()["mode"] = 4;
        t.doc["nodes"][0]["scale"] = {1,0,1};
        rejects(t, "non-invertible");
        t.doc["nodes"][0].erase("scale");
        t.primitive()["attributes"].erase("POSITION");
        rejects(t, "no POSITION");
        std::cout << "indices=implicit,8,16,32 nodes=2,1 bounds=-1:4 winding=0,1,2,3,5,4 errors=3\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
