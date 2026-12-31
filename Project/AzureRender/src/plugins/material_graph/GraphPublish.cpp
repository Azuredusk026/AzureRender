#include "GraphDocument.hpp"
#include "GraphFiles.hpp"
#include "assets/MaterialGraph.hpp"
#include "editor/EditorSession.hpp"
#include "runtime/AssetTypeRegistry.hpp"
#include <algorithm>

namespace azurerender::material_graph {
namespace {
Json command(EditorSession& session,const std::string& operation,Json args) {
    const auto result = session.edit(operation,std::move(args));
    if (!result) throw EditRejection(result.diagnostics.empty() ? "材质写入失败。" :
        result.diagnostics.front().value("message","材质写入失败。"));
    return result.value;
}

std::string image(EditorContext& c,const std::string& bytes,const Program& p,const char* purpose) {
    if (bytes.empty()) return {};
    const std::string generator="azure.material-graph";
    const auto hash = generationHash(bytes);
    const Json params{{"kind",purpose},{"hash",hash},{"inputs",p.images}};
    const auto output = c.project().mounts.begin()->first+":/Generated/MaterialGraphs/"+
        generationHash(params.dump()).substr(8)+".png";
    const auto path = c.project().resolve(output);
    auto& assets = c.assets();
    auto meta = path; meta += ".azmeta";
    if (fs::exists(path) || fs::exists(meta)) {
        const auto id = assets.idForPath(output);
        const auto& manifest = assets.records().at(id).generation;
        if (!manifest || manifest->generatorId!=generator || manifest->generatorVersion!=1 ||
            manifest->parametersHash!=generationHash(params.dump()) ||
            manifest->outputHashes.at(output)!=hash || files::read(path)!=bytes)
            throw EditRejection("生成贴图路径已有其他内容。");
        return id;
    }
    GeneratorRegistry registry;
    registry.add(generator,1,[&bytes](const GenerationRequest&){return bytes;});
    return assets.generateAsset(registry,generator,output,params,p.images,{},
        "Azure Material Graph v1 / project images",[&](const auto& data) {
            if (data!=bytes) throw EditRejection("生成贴图与编译结果不一致。");
        });
}

std::string signature(const MaterialData& doc,const Json& graph) {
    return generationHash(doc.encode().dump()+"\n"+graph.dump());
}
}

Paths imagePaths(const EditorContext& context,const Program& p) {
    Paths result;
    for (const auto& ref:p.images) {
        const auto& assets = context.assets();
        const auto id = ref.find(":/")==std::string::npos ? ref : assets.idForPath(ref);
        const auto& path = assets.records().at(id).path;
        if (!assetTypeRegistry().matches(path,{"image"}))
            throw Failure("Texture",0,"纹理节点需要已导入的图像。");
        result.emplace(ref,path);
    }
    return result;
}

std::vector<std::string> Source::choices(const EditorContext& context) {
    std::vector<std::string> options;
    if (!context.isProject()) return options;
    const auto root=context.project().file.parent_path()/"MaterialGraphs";
    for (const auto& [id,record] : context.assets().records()) {
        if (record.path.extension()!=".azurematerial") continue;
        std::error_code ec;
        if (fs::is_regular_file(record.path,ec) && fs::is_regular_file(root/(id+".azmatgraph"),ec) &&
            fs::is_regular_file(root/(id+".frag"),ec)) options.push_back(record.virtualPath);
    }
    std::sort(options.begin(),options.end());
    return options;
}

std::string Source::unusedFile(const EditorContext& context,const fs::path& directory) {
    if (!context.isProject() || context.project().mounts.empty()) throw EditRejection("请先打开工程");
    const auto& roots=context.project().mounts;
    const auto& preferred=roots.count("assets") ? roots.at("assets") : roots.begin()->second;
    const auto folder=fs::canonical(directory.empty() ? preferred : directory);
    if (!fs::is_directory(folder)) throw EditRejection("请选择工程中的文件夹");
    for (const auto& [name,root] : roots) {
        std::error_code ec;
        const auto mount=fs::canonical(root,ec);
        if (ec) continue;
        const auto relative=folder.lexically_relative(mount);
        if (relative.empty() || relative.is_absolute() || *relative.begin()=="..") continue;
        for (unsigned n=1;n<=10000;++n) {
            const auto suffix=n==1 ? std::string{} : "-"+std::to_string(n);
            const auto file=folder/("Graph"+suffix+".azurematerial");
            if (!fs::exists(fs::symlink_status(file))) return name+":/"+file.lexically_relative(mount).generic_u8string();
        }
        throw EditRejection("目录中的同名材质过多，请选择其他目录");
    }
    throw EditRejection("材质图须位于工程挂载目录");
}

Source Source::locate(EditorSession& session,const std::string& ref,bool create) {
    auto& c = session.context();
    if (!c.isProject()) throw EditRejection("材质图需要工程资产数据库。");
    Source s;
    s.reference = ref;
    if (ref.find(":/")==std::string::npos && !create)
        s.reference = c.assets().records().at(ref).virtualPath;
    if (!c.project().mounts.count(s.reference.substr(0,s.reference.find(":/"))))
        throw EditRejection("材质图只能写到工程挂载路径。");
    s.material = c.project().resolve(s.reference);
    if (s.material.extension()!=".azurematerial") throw EditRejection("请选择 .azurematerial 文件。");
    if (create) {
        files::check(s.material,{});
        s.asset = command(session,"material.create",{{"destination",s.reference},{"type","azure.pbr"}}).at("asset");
    } else s.asset = c.assets().idForPath(s.reference);
    const auto root = c.project().file.parent_path();
    s.graph = files::child(root,fs::path("MaterialGraphs")/(s.asset+".azmatgraph"));
    s.shader = files::child(root,fs::path("MaterialGraphs")/(s.asset+".frag"));
    s.materialBytes = files::read(s.material);
    if (!create) {
        s.graphBytes = files::read(s.graph);
        s.shaderBytes = files::read(s.shader);
    }
    return s;
}

Graph Source::read() const {
    const auto file = Json::parse(graphBytes);
    const auto& program = file.at("graph");
    if (file.size()!=4 || file.at("schemaVersion")!=1 || file.at("asset")!=asset ||
        file.at("signature")!=signature(MaterialData::parse(Json::parse(materialBytes)),program))
        throw EditRejection("图源与材质版本不一致。");
    auto result = Graph::parse(program);
    if (Program::compile(result).fragment()!=shaderBytes)
        throw EditRejection("片段着色器与图源不一致。");
    return result;
}

void Source::publish(EditorSession& session,const Graph& data,const Program& p,const Bake& baked) {
    auto& c = session.context();
    if (c.assets().idForPath(reference)!=asset || c.project().resolve(reference)!=material)
        throw EditRejection("材质标识已变化，请重新打开。");
    files::check(material,materialBytes);
    session.contentDirectories().cancelRefresh();
    const auto rgb = image(c,baked.albedo,p,"albedo");
    const auto inputs = image(c,baked.atlas,p,"inputs");
    auto doc = p.material(baked.uniform,rgb,inputs);
    static_cast<void>(doc.interpret([&](const auto& id){return c.assets().resolve(id);}));
    doc.authoringGraph = MaterialGraph::fromMaterial(doc).encode();
    const auto graphData=data.encode();
    const Json file{{"schemaVersion",1},{"asset",asset},{"signature",signature(doc,graphData)},{"graph",graphData}};
    files::Replacement source(graph,graphBytes,file.dump(2)+"\n");
    files::Replacement fragment(shader,shaderBytes,p.fragment());
    files::check(material,materialBytes);
    if (doc.encode()!=Json::parse(materialBytes))
        command(session,"material.graph",{{"asset",asset},{"graph",doc.authoringGraph}});
    source.accept();
    fragment.accept();
    materialBytes = files::read(material);
}
}
