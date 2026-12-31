#include "GraphCompiler.hpp"
#include "assets/GenerationManifest.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <set>

namespace azurerender::material_graph {
namespace {
Value vector(const Json& v) {
    if (v.is_number()) return {v.get<float>(),0,0};
    return {v.at(0).get<float>(),v.at(1).get<float>(),v.size()==2?0.F:v.at(2).get<float>()};
}

const std::map<std::string,Op> math{
    {"add",Op::Add},{"subtract",Op::Subtract},{"multiply",Op::Multiply},
    {"divide",Op::Divide},{"min",Op::Min},{"max",Op::Max}
};

// Output controls have already been folded into the material. Keep only
// instructions used by RGB, in pin order, independent of link creation order.
void lowerColor(Program& p) {
    std::vector<Instruction> result;
    std::vector<int> registers(p.code.size(),-1);
    int nextParameter=3;
    std::function<int(int)> emit = [&](int id) {
        if (registers.at(id)>=0) return registers[id];
        auto ins=p.code.at(id);
        switch (ins.op) {
        case Op::Constant: case Op::UV: break;
        case Op::Scale: case Op::Scroll: case Op::Sample: ins.a=emit(ins.a); break;
        default:
            ins.a=emit(ins.a);
            ins.b=emit(ins.b);
            if (ins.op==Op::Mix) ins.c=emit(ins.c);
        }
        ins.parameter=nextParameter;
        nextParameter+=ins.parameterCount();
        registers[id]=int(result.size());
        result.push_back(ins);
        return registers[id];
    };
    p.color=emit(p.color);
    p.code=std::move(result);
}
}

float arithmetic(Op op,float a,float b) {
    float value = 0;
    switch (op) {
    case Op::Add: value=a+b; break;
    case Op::Subtract: value=a-b; break;
    case Op::Multiply: value=a*b; break;
    case Op::Divide: value=std::abs(b)<.00001F ? 0.F : a/b; break;
    case Op::Min: value=std::min(a,b); break;
    case Op::Max: value=std::max(a,b); break;
    default: throw std::logic_error("Expected a math instruction");
    }
    return std::clamp(value,-65504.F,65504.F);
}

Program Program::compile(const Graph& graph) {
    const auto order = graph.sequence();
    const auto& output = graph.node(graph.output());
    Program p;
    p.toon = output.kind=="StylizedToon";
    std::set<Id> used{output.id};
    for (auto it=order.rbegin();it!=order.rend();++it)
        if (used.count(*it)) for (const auto& w:graph.wires) if (w.target==*it) used.insert(w.source);
    std::map<Id,int> bound;
    std::vector<bool> varying;
    auto emit = [&](Instruction ins,bool perPixel) {
        p.code.push_back(ins);
        varying.push_back(perPixel);
        return int(p.code.size()-1);
    };
    auto constant = [&](Value value){return emit({Op::Constant,0,0,0,value},false);};
    const auto uv = emit({Op::UV},true);
    for (const Id id:order) {
        if (!used.count(id)) continue;
        const auto& n = graph.node(id);
        const auto& fields = n.fields;
        auto input = [&](const std::string& pin) {
            if (const auto source=graph.input(id,pin)) return bound.at(source);
            return pin=="uv" ? uv : constant(vector(fields.at(pin)));
        };
        const auto& kind = n.kind;
        int result;
        if (kind=="Constant") result = input("color");
        else if (kind=="Scalar") result = input("value");
        else if (kind=="UVScale") result = emit({Op::Scale,input("uv"),0,0,
                                                vector(fields.at("scale")),vector(fields.at("offset"))},true);
        else if (kind=="UVScroll") result = emit({Op::Scroll,input("uv"),0,0,vector(fields.at("speed"))},true);
        else if (kind=="Texture") {
            const auto path = fields.at("asset").get<std::string>();
            if (path.empty()) throw Failure("Texture",id,"先为纹理节点选择图像。");
            auto it = std::find(p.images.begin(),p.images.end(),path);
            const auto index = int(it-p.images.begin());
            if (index>=4) throw Failure("Budget",id,"每个材质最多采样四张不同的纹理。");
            if (it==p.images.end()) p.images.push_back(path);
            result = emit({Op::Sample,input("uv"),index},true);
        } else if (kind=="Fresnel") result = emit({Op::Fresnel,input("power"),input("bias")},true);
        else if (kind=="Mix") {
            const int a = input("a"), b = input("b"), f = input("t");
            result = emit({Op::Mix,a,b,f},varying[a] || varying[b] || varying[f]);
        } else if (kind=="Math") {
            const int a = input("a"), b = input("b");
            const auto op = math.at(fields.at("op").get<std::string>());
            if (varying[a] || varying[b]) result=emit({op,a,b},true);
            else result=constant({arithmetic(op,p.code[a].literal[0],p.code[b].literal[0]),0,0});
        } else {
            p.color = input("baseColor");
            p.varying = varying[p.color];
            const auto parameter = [&](const char* name) {
                const auto source = input(name);
                if (varying[source]) throw Failure("TypeMismatch",id,std::string(name)+" 需要空间和时间上恒定的标量。");
                return std::clamp(p.code[source].literal[0],0.F,1.F);
            };
            p.first = parameter(p.toon ? "shadowBorder" : "roughness");
            p.second = parameter(p.toon ? "shadowBlur" : "metallic");
            if (p.toon) p.shadow = vector(fields.at("shadowColor"));
            break;
        }
        bound[id] = result;
    }
    lowerColor(p);
    // A uniform change is an ordinary texture reload. Only a different
    // expression layout needs a new mesh shader and graphics pipelines.
    p.key = generationHash(p.varying ? p.kernel() : p.fragment()).substr(8);
    return p;
}

MaterialData Program::material(Value uniform,const std::string& baked,const std::string& atlas) const {
    auto doc = MaterialData::defaults(toon ? "azure.profile" : "azure.pbr");
    if (varying) uniform={1,1,1};
    const Json base = {uniform[0],uniform[1],uniform[2],1.F};
    if (toon) {
        auto& surface = doc.surface;
        auto& gltf = surface["materials"][0];
        auto& controls = gltf["extras"]["azureRenderMaterial"]["stylizedToon"];
        controls = {{"schemaVersion",1},{"shadowBorder",first},{"shadowBlur",second},{"shadowColor",shadow}};
        auto& pbr = gltf["pbrMetallicRoughness"];
        pbr = {{"baseColorFactor",base},{"metallicFactor",0.0}};
        auto image = [&](const std::string& id) {
            const auto index = doc.textures.size();
            doc.textures[std::to_string(index)] = {{"asset",id},{"usage","albedo"}};
            surface["textures"].push_back({{"source",index}});
            return index;
        };
        if (!baked.empty()) pbr["baseColorTexture"] = {{"index",image(baked)}};
        if (!atlas.empty()) {
            controls["matcapTex"] = image(atlas);
            controls["matcapEnabled"] = false;
        }
    } else {
        doc.parameters["baseColor"] = base;
        doc.parameters["roughness"] = first;
        doc.parameters["metallic"] = second;
        if (!baked.empty()) doc.textures["albedo"] = {{"asset",baked},{"usage","albedo"}};
        if (!atlas.empty()) doc.textures["emissive"] = {{"asset",atlas},{"usage","emissive"}};
    }
    doc.validate();
    return doc;
}
}
