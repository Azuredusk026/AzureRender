#pragma once
#include <nlohmann/json.hpp>
#include <array>
#include <cstdint>
#include <string>
#include <vector>
#include <stdexcept>

namespace azurerender::material_graph {
using Json = nlohmann::json;
using Id = std::uint32_t;
using Value = std::array<float, 3>;

struct Failure : std::invalid_argument {
    std::string code;
    Id node;
    Failure(std::string reason, Id id, const std::string& what)
        : std::invalid_argument(what), code(std::move(reason)), node(id) {}
};

enum class Type { Number, Color, UV, Surface };
struct Pin {
    std::string name;
    Type type;
};

struct NodeType {
    std::string name;
    Type output;
    std::vector<Pin> inputs;
    Json defaults;
};
const std::vector<NodeType>& types();
const NodeType& lookup(const std::string& kind);
const char* label(Type type);
struct Node {
    Id id;
    std::string kind;
    Json fields;
    const NodeType& type() const { return lookup(kind); }
};
void validateFields(const Node&);
struct Wire {
    Id source, target;
    std::string pin;
};

// The graph owns stable node numbers. Port indices are only a UI concern.
struct Graph {
    Id next = 3;
    std::vector<Node> nodes;
    std::vector<Wire> wires;
    static Graph initial();
    static Graph parse(const Json&);
    Json encode() const;
    const Node& node(Id) const;
    Id input(Id target, const std::string& pin) const;
    Id output() const;
    std::vector<Id> sequence() const;
    Graph changed(const std::string& action, const Json&) const;
};
}
