#include "GraphCompiler.hpp"
#include <iomanip>
#include <sstream>

namespace azurerender::material_graph {
namespace {
std::string reg(int index) { return "mg"+std::to_string(index); }
std::string literal(const Value& v) {
    std::ostringstream f;
    f.imbue(std::locale::classic());
    f<<std::scientific<<std::setprecision(8)<<"vec3("<<v[0]<<","<<v[1]<<","<<v[2]<<")";
    return f.str();
}

std::string word(int index) {
    const auto x=std::to_string(2*(index%(width/2))+1), y=std::to_string(2*(index/(width/2))+1);
    return "packUnorm4x8(textureGather(MG_ATLAS,vec2("+x+","+y+")/vec2("+
        std::to_string(width)+","+std::to_string(height)+"),3).wzxy)";
}

std::string parameter(int index,int count) {
    const auto f=[](int i){return "uintBitsToFloat("+word(i)+")";};
    return "vec3("+f(index)+","+f(index+1)+","+(count==2?"0.0":f(index+2))+")";
}

// No asset name, graph text or user-supplied expression enters the shader.
std::string expression(const Instruction& x,bool dynamic) {
    const auto a = reg(x.a), b = reg(x.b);
    const auto texture=std::string(dynamic ? "MG_ATLAS" : "images");
    std::string op;
    switch (x.op) {
    case Op::Constant: return dynamic ? parameter(x.parameter,3) : literal(x.literal);
    case Op::UV: return "vec3(mgUv,0.0)";
    case Op::Scale: return "clamp("+a+"*"+(dynamic?parameter(x.parameter,2):literal(x.literal))+
        "+"+(dynamic?parameter(x.parameter+2,2):literal(x.offset))+",-65504.0,65504.0)";
    case Op::Scroll: return a+"+"+(dynamic?parameter(x.parameter,2):literal(x.literal))+"*mgTime";
    case Op::Sample: {
        const auto origin = "ivec2("+std::to_string(x.b%2*tile)+","+std::to_string(tableRows+x.b/2*tile)+")";
        return "texelFetch("+texture+","+origin+"+ivec2(fract("+a+".xy)*"+std::to_string(tile)+".0),0).rgb";
    }
    case Op::Fresnel: return "vec3("+b+".x+(1.0-"+b+".x)*pow(1.0-mgFacing,clamp("+a+".x,0.01,32.0)))";
    case Op::Mix: return "mix("+a+","+b+",clamp("+reg(x.c)+".x,0.0,1.0))";
    case Op::Add: op=a+"+"+b; break;
    case Op::Subtract: op=a+"-"+b; break;
    case Op::Multiply: op=a+"*"+b; break;
    case Op::Divide: op="abs("+b+".x)<0.00001 ? vec3(0.0) : "+a+"/"+b+".x"; break;
    case Op::Min: op="min("+a+","+b+")"; break;
    case Op::Max: op="max("+a+","+b+")"; break;
    }
    return "clamp("+op+",-65504.0,65504.0)";
}

std::string body(const Program& p,bool dynamic) {
    std::string result;
    for (int i=0;i<=p.color;++i)
        result += "    vec3 "+reg(i)+" = "+expression(p.code[i],dynamic)+";\n";
    return result;
}
}

std::string Program::fragment() const {
    std::string source =
        "#version 450\n"
        "layout(location=0) in vec2 mgUv;\n"
        "layout(location=1) in vec3 surfaceNormal;\n"
        "layout(location=2) in vec3 toEye;\n"
        "layout(location=0) out vec4 result;\n"
        "layout(set=0,binding=0) uniform sampler2D images;\n"
        "layout(push_constant) uniform Frame { float mgTime; };\n"
        "void main() {\n"
        "    float mgFacing = clamp(dot(normalize(surfaceNormal),normalize(toEye)),0.0,1.0);\n";
    return source+body(*this,false)+"    result = vec4("+reg(color)+",1.0);\n}\n";
}

std::string Program::kernel() const {
    return body(*this,true)+"    baseColor.rgb = "+reg(color)+";\n";
}

std::string Program::hook() const {
    if (!varying) return {};
    // A texture from a different program must never be interpreted as this layout.
    const auto tag = header(*this);
    std::string match=" && all(equal(textureSize(MG_ATLAS,0),ivec2("+
        std::to_string(width)+","+std::to_string(height)+")))";
    for (int i=0;i<3;++i) {
        std::uint32_t bits=0;
        for (int b=0;b<4;++b) bits|=std::uint32_t(tag[i*4+b])<<(8*b);
        match+="\n    && "+word(i)+"=="+std::to_string(bits)+"u";
    }
    const auto evaluate=match+") {\n"
        "    vec2 mgUv = textureCoordinate;\n"
        "    float mgTime = azureView.cameraForward.w;\n"
        "    float mgFacing = clamp(dot(geometricNormal,normalize(azureView.cameraPosition.xyz-worldPosition)),0.0,1.0);\n"+
        kernel()+"}\n#undef MG_ATLAS\n";
    return "#define MG_ATLAS AZ_TEX_SPECULAR_EMISSIVE\nif (normalFlags.y == 0.0"+evaluate+
           "#define MG_ATLAS AZ_TEX_MATCAP\nif (normalFlags.y >= 2.0"+evaluate;
}
}
