#include "ParticlePool.hpp"
#include "assets/GltfLoader.hpp"
#include "editor/EditorContext.hpp"
#include "editor/commands/EditRegistry.hpp"
#include "scene/ParticlePose.hpp"
#include "scene/RenderResourceReferences.hpp"
#include <fstream>

namespace azurerender::vfx_editor {
namespace {
constexpr auto generator = "azure.vfx-pool";
constexpr auto maxBytes = 24 * 1024 * 1024;

std::string readBounded(const std::filesystem::path& path, std::uintmax_t limit) {
    const auto length = std::filesystem::file_size(path);
    if (length>limit) throw EditRejection("The particle pool or texture exceeds the file size limit.");
    std::ifstream input(path,std::ios::binary);
    std::string bytes(static_cast<std::size_t>(length),'\0');
    if (!input.read(bytes.data(),static_cast<std::streamsize>(length)) || input.peek()!=EOF)
        throw EditRejection("The particle asset changed while loading. Try again.");
    return bytes;
}

const SceneResource& resource(const EditorContext& c, const SceneNode& node) {
    const auto& resources = c.scene().resources;
    const auto it = std::find_if(resources.begin(),resources.end(),
        [&](const auto& r){ return r.id == node.resourceId; });
    if (it == resources.end()) throw EditRejection("Choose a model with a rigid particle pool.");
    return *it;
}

std::optional<Pool> recipe(const AssetRecord& record) {
    if (!record.generation || record.generation->generatorId != generator) return {};
    const auto& manifest = *record.generation;
    if (manifest.generatorVersion != 1) throw EditRejection("Unsupported particle pool version.");
    const auto bytes = readBounded(record.path,maxBytes);
    if (manifest.outputHashes.size()!=1 || manifest.outputHashes.begin()->second!=generationHash(bytes))
        throw EditRejection("The particle pool has external changes. The file has been preserved.");
    const auto json = Json::parse(bytes);
    const auto& fields = json.at("asset").at("extras").at("azureParticlePool");
    if (manifest.parametersHash != generationHash(fields.dump()))
        throw EditRejection("The pool settings differ from the generation record.");
    return Pool::parse(fields);
}
}

Json Pool::encode() const {
    auto curve = Json::array();
    for (const auto& key : keys)
        curve.push_back({{"time",key.time},{"size",key.size},{"color",key.color}});
    return {{"schemaVersion",1},{"slots",slots},{"frames",frames},{"geometry",geometry},
            {"texture",texture},{"columns",columns},{"rows",rows},{"keys",std::move(curve)}};
}

Pool Pool::parse(const Json& fields) {
    const auto integer = [](int limit) {
        return Json{{"type","integer"},{"minimum",1},{"maximum",limit}};
    };
    const auto range = [](float limit) {
        return Json{{"type","number"},{"minimum",0},{"maximum",limit}};
    };
    const Json rgba{{"type","array"},{"minItems",4},{"maxItems",4},{"items",range(1)}};
    const Json key{{"type","object"},{"required",{"time","size","color"}},
                   {"properties",{{"time",range(1)},{"size",range(8)},{"color",rgba}}}};
    const Json curve{{"type","array"},{"minItems",2},{"maxItems",16},{"items",key}};
    EditRegistry::validate(fields,{{"type","object"},{"required",{"schemaVersion","slots","frames",
        "geometry","texture","columns","rows","keys"}},{"properties",{{"schemaVersion",integer(1)},
        {"slots",integer(4096)},{"frames",integer(64)},{"geometry",{{"type","string"}}},
        {"texture",{{"type","string"},{"maxLength",512}}},{"columns",integer(64)},
        {"rows",integer(64)},{"keys",curve}}}});
    Pool pool;
    fields.at("slots").get_to(pool.slots);
    fields.at("frames").get_to(pool.frames);
    fields.at("geometry").get_to(pool.geometry);
    fields.at("texture").get_to(pool.texture);
    fields.at("columns").get_to(pool.columns);
    fields.at("rows").get_to(pool.rows);
    if (pool.slots*pool.frames > 4096 || pool.frames % (pool.columns*pool.rows) != 0)
        throw EditRejection("Slots times frames cannot exceed 4096. Use equal frame counts for every tile.");
    if (pool.geometry != "quad" && pool.geometry != "octahedron")
        throw EditRejection("Choose a quad or an octahedron for the particle shape.");
    pool.keys.clear();
    for (const auto& k : fields.at("keys")) {
        const Key value{k.at("time"),k.at("size"),k.at("color").get<std::array<float,4>>()};
        if (!pool.keys.empty() && value.time <= pool.keys.back().time)
            throw EditRejection("Each keyframe must occur after the previous one.");
        pool.keys.push_back(value);
    }
    if (pool.keys.front().time != 0 || pool.keys.back().time != 1)
        throw EditRejection("The curve must span the full lifetime from 0 to 1.");
    return pool;
}

Key Pool::sample(float time) const {
    if (time <= 0) return keys.front();
    if (time >= 1) return keys.back();
    const auto b = std::upper_bound(keys.begin(),keys.end(),time,[](float t,const Key& k){return t < k.time;});
    const auto& a = *(b-1);
    const float f = (time-a.time)/(b->time-a.time);
    Key k{time,a.size+f*(b->size-a.size),{}};
    for (int i=0; i<4; ++i) k.color[i] = a.color[i]+f*(b->color[i]-a.color[i]);
    return k;
}

const PoolInfo& PoolCache::inspect(const EditorContext& c, const SceneNode& node) {
    const auto& path = resource(c,node).path;
    if (path == path_ && version_ == c.assetBindingVersion()) return info_;
    const auto model = loadGltfAsset(path.u8string());
    auto pose = bindAnimationPose(model);
    // Run the same rigid-root and joint-order checks as the native renderer.
    sampleParticlePose({},model,pose,0,2,scene::identityMatrix(),{0,0,1},{0,1,0});
    PoolInfo info;
    info.roots = model.jointNodes.size();
    info.reference = path.filename().u8string();
    for (const auto& [id,record] : c.assets().records()) {
        if (record.path!=path) continue;
        info.asset = id;
        info.reference = record.virtualPath;
        info.recipe = recipe(record);
        break;
    }
    if (info.recipe && info.roots != std::size_t(info.recipe->slots*info.recipe->frames))
        throw EditRejection("The particle pool root count differs from its generation record.");
    info_ = std::move(info);
    path_ = path;
    version_ = c.assetBindingVersion();
    return info_;
}

void PoolCache::validateClip(int index) const {
    particle_pose::displacement(loadGltfAsset(path_.u8string()),index);
}

std::string encodePool(const GenerationRequest& request);

std::string generatePool(EditorContext& c, const Pool& pool) {
    auto& assets = c.assets();
    const auto fields = pool.encode();
    std::vector<std::string> inputs;
    std::string inputHash;
    if (!pool.texture.empty()) {
        const auto path = assets.resolveReference(pool.texture);
        inputHash = generationHash(readBounded(path,12*1024*1024));
        inputs.push_back(pool.texture);
    }
    const auto output = c.project().mounts.begin()->first + ":/Generated/Particles/pool-" +
                        generationHash(fields.dump()+inputHash).substr(8) + ".gltf";
    auto meta = c.project().resolve(output);
    meta += ".azmeta";
    if (std::filesystem::exists(c.project().resolve(output)) || std::filesystem::exists(meta)) {
        const auto id = assets.idForPath(output);
        const auto& item = assets.records().at(id);
        const auto& source = item.generation;
        if (!source || source->generatorId != generator || source->generatorVersion != 1 ||
            source->parametersHash != generationHash(fields.dump()) ||
            (!pool.texture.empty() && source->inputHashes.at(pool.texture)!=inputHash) ||
            source->outputHashes.at(output) != generationHash(readBounded(item.path,maxBytes)))
            throw EditRejection("A different particle pool already exists at this path.");
        return id;
    }
    GeneratorRegistry generators;
    generators.add(generator,1,[&inputHash](const GenerationRequest& request) {
        if (!request.inputs.empty() && generationHash(request.inputs.front().bytes)!=inputHash)
            throw EditRejection("The atlas changed during generation. Try again.");
        return encodePool(request);
    });
    return assets.generateAsset(generators,generator,output,fields,inputs,{},
        "Azure VFX pool v1 / project texture",[](const std::string& bytes) {
            if (bytes.size() > maxBytes) throw EditRejection("The generated particle pool exceeds 24 MiB.");
        });
}

void replacePool(EditorContext& c, const Pool& pool) {
    auto& scene = c.scene();
    auto& node = *c.selectedNode();
    const auto old = node.resourceId;
    const auto id = generatePool(c,pool);
    if (id == old) return;
    if (std::none_of(scene.resources.begin(),scene.resources.end(),[&](const auto& r){return r.id==id;}))
        scene.resources.push_back({id,"gltf",c.assets().resolve(id)});
    node.resourceId = id;
    if (!scene::referencedRenderResources(scene.nodes).count(old))
        scene.resources.erase(std::remove_if(scene.resources.begin(),scene.resources.end(),
            [&](const auto& r){return r.id == old;}),scene.resources.end());
}
}
