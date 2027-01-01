#include "ParticlePool.hpp"
#include "assets/GeneratorRegistry.hpp"
#include "assets/geometry/EmbeddedGltfWriter.hpp"
#include "assets/image/ImageCodec.hpp"
#include <algorithm>
#include <cmath>

namespace azurerender::vfx_editor {
namespace {
using Writer = geometry::EmbeddedGltfWriter;

// White texel for solid-colour pools. Imported atlases live inside the glTF.
void texture(Writer& out, const GenerationRequest& request, const Pool& pool) {
    Json image;
    if (request.inputs.empty()) {
        image["uri"] = "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAAC0lEQVR4nGP4DwQACfsD/fteaysAAAAASUVORK5CYII=";
    } else {
        const auto& bytes = request.inputs.at(0).bytes;
        const bool png = bytes.compare(0,8,"\x89PNG\r\n\x1a\n") == 0;
        if (!png && bytes.compare(0,3,"\xff\xd8\xff") != 0)
            throw std::invalid_argument("Choose a PNG or JPEG atlas.");
        out.bytes.assign(bytes.begin(),bytes.end());
        const auto decoded = decodeImageBytes(out.bytes);
        if (decoded.width%pool.columns || decoded.height%pool.rows)
            throw std::invalid_argument("The atlas width and height must be divisible by the column and row counts.");
        out.data["bufferViews"].push_back({{"buffer",0},{"byteOffset",0},{"byteLength",bytes.size()}});
        image = {{"bufferView",0},{"mimeType",png?"image/png":"image/jpeg"}};
    }
    out.data["images"] = Json::array({image});
    out.data["textures"] = Json::array({{{"source",0}}});

    // The runtime unlit layer multiplies the atlas by each root's vertex RGBA.
    const auto profile = Json::parse(R"({
        "schemaVersion":2, "class":"generic", "features":["unlit-surface","unlit-texture-layers"],
        "surface":{"schemaVersion":2,"lighting":"unlit","vertexColor":true,
          "layers":[{"role":"base","texture":0,"sampleMode":"rgba",
            "uv":{"set":0,"scaleOffset":[1,1,0,0],"rotation":[1,0,0,1],"speed":[0,0]}}],
          "tint":[1,1,1,1],"blendTint":[0,0,0,0],"clock":{"rate":1,"offsetSeconds":0},
          "softIntersection":{"enabled":false,"distance":1,"bias":0},
          "highlightExpansion":{"threshold":1,"gain":0},"postExposureWeight":1,
          "globalColorWeight":1,"composite":"alpha"}
    })");
    out.data["materials"].push_back({{"name","Particle"},{"alphaMode","BLEND"},{"doubleSided",true},
        {"pbrMetallicRoughness",{{"baseColorTexture",{{"index",0}}}}},
        {"extras",{{"azureRenderMaterial",profile}}}});
}

struct Mesh {
    std::vector<float> positions, normals, uv;
    std::vector<std::uint32_t> indices;
};

Mesh shape(const std::string& kind) {
    if (kind == "quad") return {{-.5F,-.5F,0, .5F,-.5F,0, .5F,.5F,0, -.5F,.5F,0},
        {0,0,1, 0,0,1, 0,0,1, 0,0,1},{0,1, 1,1, 1,0, 0,0},{0,1,2,0,2,3}};
    return {{0,.5F,0, .5F,0,0, 0,0,.5F, -.5F,0,0, 0,0,-.5F, 0,-.5F,0},
            {0,1,0, 1,0,0, 0,0,1, -1,0,0, 0,0,-1, 0,-1,0},
            {.5F,0, 1,.5F, .75F,.5F, 0,.5F, .25F,.5F, .5F,1},
            {0,2,1,0,3,2,0,4,3,0,1,4,5,1,2,5,2,3,5,3,4,5,4,1}};
}

void frames(Writer& out, const Pool& pool) {
    const auto mesh = shape(pool.geometry);
    const auto indices = out.indices(mesh.indices);
    const auto normals = out.accessor(mesh.normals,3,"VEC3");
    for (int i=0; i<pool.frames; ++i) {
        const auto key = pool.sample(pool.frames == 1 ? 0.F : float(i)/(pool.frames-1));
        auto positions = mesh.positions;
        for (auto& x : positions) x *= std::max(key.size,.0001F);
        auto uv = mesh.uv;
        const int tile = i*pool.columns*pool.rows / pool.frames;
        std::vector<float> colors;
        for (std::size_t v=0; v<uv.size(); v+=2) {
            uv[v] = (uv[v]+tile%pool.columns)/pool.columns;
            uv[v+1] = (uv[v+1]+tile/pool.columns)/pool.rows;
            colors.insert(colors.end(),key.color.begin(),key.color.end());
            if (key.size == 0) colors.back() = 0;
        }
        const Json attrs{{"POSITION",out.accessor(positions,3,"VEC3",true)},{"NORMAL",normals},
                         {"TEXCOORD_0",out.accessor(uv,2,"VEC2")},{"COLOR_0",out.accessor(colors,4,"VEC4")}};
        out.data["meshes"].push_back({{"primitives",Json::array({
            {{"attributes",attrs},{"indices",indices},{"material",0},{"mode",4}}})}});
    }
}
}

std::string encodePool(const GenerationRequest& request) {
    const auto pool = Pool::parse(request.parameters);
    Writer out("Azure VFX pool v1");
    out.data["asset"]["extras"]["azureParticlePool"] = request.parameters;
    texture(out,request,pool);
    frames(out,pool);
    auto roots = Json::array();
    for (int i=0; i<pool.frames*pool.slots; ++i) {
        roots.push_back(i);
        out.data["nodes"].push_back({{"mesh",i%pool.frames}});
    }
    out.data["scenes"].push_back({{"nodes",std::move(roots)}});
    // A neutral clip selects the standard rigid joint mapping on load.
    const auto time = out.accessor({0,1},1,"SCALAR",true);
    const auto translation = out.accessor({0,0,0,0,0,0},3,"VEC3");
    out.data["animations"] = Json::array({{{"name","Pool"},
        {"samplers",Json::array({{{"input",time},{"output",translation}}})},
        {"channels",Json::array({{{"sampler",0},{"target",{{"node",0},{"path","translation"}}}}})}}});
    return out.finish();
}
}
