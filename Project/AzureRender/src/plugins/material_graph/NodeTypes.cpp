#include "Graph.hpp"
#include <algorithm>
#include <cmath>

namespace azurerender::material_graph {
const std::vector<NodeType>& types() {
    using T = Type;
    static const std::vector<NodeType> registry{
        {"Constant",T::Color,{},{{"color",{.82,.24,.09}}}},
        {"Scalar",T::Number,{},{{"value",.5}}},
        {"Texture",T::Color,{{"uv",T::UV}},{{"asset",""}}},
        {"UVScale",T::UV,{{"uv",T::UV}},{{"scale",{1,1}},{"offset",{0,0}}}},
        {"UVScroll",T::UV,{{"uv",T::UV}},{{"speed",{.2,0}}}},
        {"Mix",T::Color,{{"a",T::Color},{"b",T::Color},{"t",T::Number}},
            {{"a",{0,0,0}},{"b",{1,1,1}},{"t",.5}}},
        {"Fresnel",T::Number,{{"power",T::Number}},{{"power",3.0},{"bias",.04}}},
        {"Math",T::Number,{{"a",T::Number},{"b",T::Number}},{{"op","multiply"},{"a",1.0},{"b",.5}}},
        {"PBR",T::Surface,{{"baseColor",T::Color},{"roughness",T::Number},{"metallic",T::Number}},
            {{"baseColor",{.8,.8,.8}},{"roughness",.55},{"metallic",0.0}}},
        {"StylizedToon",T::Surface,{{"baseColor",T::Color},{"shadowBorder",T::Number},{"shadowBlur",T::Number}},
            {{"baseColor",{.8,.8,.8}},{"shadowBorder",.5},{"shadowBlur",.08},{"shadowColor",{.52,.54,.7}}}}
    };
    return registry;
}

const NodeType& lookup(const std::string& kind) {
    const auto& registry = types();
    const auto it = std::find_if(registry.begin(),registry.end(),[&](const auto& v){return v.name==kind;});
    if (it==registry.end()) throw Failure("UnknownNode",0,"未知材质节点类型。");
    return *it;
}

const char* label(Type type) {
    switch (type) {
    case Type::Number: return "float";
    case Type::Color: return "RGB";
    case Type::UV: return "UV";
    case Type::Surface: return "Surface";
    }
    return "";
}

void validateFields(const Node& n) {
    const auto& defaults = n.type().defaults;
    const auto check = [&](bool ok,const std::string& field) {
        if (!ok) throw Failure("Parameter",n.id,n.kind+" 参数无效或超出范围  "+field);
    };
    const auto number = [&](const Json& v, const std::string& key,float lo,float hi) {
        check(v.is_number() && std::isfinite(v.get<double>()) && v>=lo && v<=hi,key);
    };
    check(n.fields.is_object() && n.fields.size()==defaults.size(),"fields");
    for (const auto& [key,sample] : defaults.items()) {
        check(n.fields.contains(key),key);
        const auto& v = n.fields.at(key);
        if (sample.is_array()) {
            check(v.is_array() && v.size()==sample.size(),key);
            for (const auto& part : v)
                number(part,key,sample.size()==2 ? -128.F : 0.F,sample.size()==2 ? 128.F : 1.F);
        } else if (key=="op") {
            check(v=="add" || v=="subtract" || v=="multiply" || v=="divide" || v=="min" || v=="max",key);
        } else if (key=="asset") {
            check(v.is_string() && v.get_ref<const std::string&>().size()<=512 &&
                v.get_ref<const std::string&>().find('\0')==std::string::npos,key);
        } else if (key=="power") number(v,key,.01F,32.F);
        else if (n.kind=="Math" || n.kind=="Scalar") number(v,key,-1024.F,1024.F);
        else number(v,key,0,1);
    }
}
}
