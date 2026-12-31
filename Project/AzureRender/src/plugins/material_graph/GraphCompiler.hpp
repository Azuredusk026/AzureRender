#pragma once
#include "Graph.hpp"
#include "assets/MaterialData.hpp"
#include <filesystem>
#include <map>

namespace azurerender::material_graph {
// Expressions are lowered once. The bake and the GLSL emitter read the same
// ordered, bounded register program, including defaults for unconnected pins.
enum class Op {
    Constant, UV, Scale, Scroll, Sample, Fresnel, Mix, Add, Subtract, Multiply, Divide, Min, Max
};
struct Instruction {
    Op op;
    int a = 0, b = 0, c = 0;
    Value literal{};
    Value offset{};
    int parameter = 0;
    int parameterCount() const {
        if (op==Op::Scale) return 4;
        if (op==Op::Scroll) return 2;
        return op==Op::Constant ? 3 : 0;
    }
};
struct Program {
    std::vector<Instruction> code;
    std::vector<std::string> images;
    int color = 0;
    bool toon = false, varying = false;
    float first = 0, second = 0;
    Value shadow{};
    std::string key;
    static Program compile(const Graph&);
    std::string fragment() const;
    std::string kernel() const;
    std::string hook() const;
    MaterialData material(Value uniform,const std::string& baked,const std::string& atlas) const;
};

// Each 2x2 alpha block is a 32-bit word, fetched with textureGather.
// Three header words plus at most nine float parameters per node.
constexpr int tile=128, width=2*tile, tableRows=10, height=width+tableRows;
static_assert(width*tableRows/4 >= 3+64*9);
using Paths = std::map<std::string,std::filesystem::path>;
float arithmetic(Op,float a,float b);
std::array<unsigned char,12> header(const Program&);
struct Bake {
    Value uniform;
    std::string albedo, atlas;
};
Bake evaluate(const Program&,const Paths& images);
}
