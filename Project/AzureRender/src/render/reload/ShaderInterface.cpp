#include "render/reload/ShaderInputs.hpp"

#include <spirv/unified1/spirv.h>
#include <algorithm>
#include <cstring>

namespace azurerender::reload {
namespace {
// Compare semantic types, never compiler-assigned IDs or source names.
// Both inputs are validated SPIR-V. Unrecognised interface types fail closed.
using Word = std::uint32_t;
using Operands = std::vector<Word>;
using Decorations = std::map<std::pair<Word, Word>, std::vector<Operands>>;
constexpr Word object = ~Word{0};

std::string values(const Operands& words, std::size_t from) {
    std::string key;
    for (; from < words.size(); ++from) key += ":" + std::to_string(words[from]);
    return key;
}

struct Interface {
    std::map<Word, Operands> types, constants;
    std::vector<Operands> variables, modes;
    Decorations decorations;
    std::multiset<std::string> signature;

    explicit Interface(const std::vector<char>& bytes) {
        if (bytes.size() < 20 || bytes.size() % 4) throw std::invalid_argument("Invalid SPIR-V length");
        Operands module(bytes.size() / 4);
        std::memcpy(module.data(), bytes.data(), bytes.size());
        if (module[0] != SpvMagicNumber) throw std::invalid_argument("Invalid SPIR-V header");
        for (std::size_t at = 5; at < module.size();) {
            const Word count = module[at] >> 16;
            if (!count || count > module.size() - at) throw std::invalid_argument("Invalid SPIR-V instruction");
            Operands op(module.begin() + at, module.begin() + at + count);
            op[0] &= 0xffff;
            at += count;
            if (op[0] >= SpvOpTypeBool && op[0] <= SpvOpTypePointer) {
                types.emplace(op.at(1), std::move(op));
                continue;
            }
            switch (op[0]) {
            case SpvOpEntryPoint: signature.insert("stage:" + std::to_string(op.at(1))); break;
            case SpvOpExecutionMode: case SpvOpExecutionModeId: modes.push_back(std::move(op)); break;
            case SpvOpDecorate: case SpvOpMemberDecorate: {
                const bool member = op[0] == SpvOpMemberDecorate;
                const auto start = member ? 3U : 2U;
                if (op.size() <= start) throw std::invalid_argument("Missing SPIR-V decoration");
                decorations[{op[1], member ? op[2] : object}].emplace_back(op.begin() + start, op.end());
                break;
            }
            case SpvOpDecorationGroup:
                throw std::invalid_argument("Grouped SPIR-V decorations require an offline rebuild");
            case SpvOpVariable: variables.push_back(std::move(op)); break;
            case SpvOpConstant: case SpvOpSpecConstant: case SpvOpSpecConstantTrue: case SpvOpSpecConstantFalse:
            case SpvOpConstantComposite: case SpvOpSpecConstantComposite:
                constants.emplace(op.at(2), std::move(op));
                break;
            default: break;
            }
        }
        for (auto& entry : decorations) std::sort(entry.second.begin(), entry.second.end());
        for (const auto& op : variables) {
            switch (op.at(3)) {
            case SpvStorageClassInput: case SpvStorageClassOutput: case SpvStorageClassUniformConstant:
            case SpvStorageClassUniform: case SpvStorageClassStorageBuffer: case SpvStorageClassPushConstant:
                signature.insert("var:" + std::to_string(op[3]) + qualifiers(op.at(2)) + type(op.at(1)));
                break;
            default: break;
            }
        }
        for (const auto& [id, op] : constants) {
            const auto attrs = qualifiers(id);
            if (!attrs.empty()) signature.insert("constant" + attrs + constant(id, 0));
        }
        for (const auto& op : modes) {
            std::string key = "mode:" + std::to_string(op.at(2));
            if (op[0] == SpvOpExecutionMode) key += values(op, 3);
            else for (std::size_t i = 3; i < op.size(); ++i) key += constant(op[i], 0);
            signature.insert(std::move(key));
        }
    }

    std::string qualifiers(Word id, Word field = object) const {
        std::string key;
        if (const auto it = decorations.find({id, field}); it != decorations.end())
            for (const auto& words : it->second)
                if (words[0] != SpvDecorationRelaxedPrecision) key += "[" + values(words, 0) + "]";
        return key;
    }
    std::string constant(Word id, unsigned depth) const {
        if (depth > 32) throw std::invalid_argument("Nested SPIR-V constants exceed the reload limit");
        const auto& op = constants.at(id);
        std::string key = "{" + std::to_string(op[0]) + type(op.at(1), depth + 1) + qualifiers(id);
        if (op[0] == SpvOpConstantComposite || op[0] == SpvOpSpecConstantComposite) {
            for (std::size_t i = 3; i < op.size(); ++i) key += constant(op[i], depth + 1);
        } else key += values(op, 3);
        return key + "}";
    }
    std::string type(Word id, unsigned depth = 0) const {
        if (depth > 32) throw std::invalid_argument("Recursive SPIR-V type requires an offline rebuild");
        const auto& op = types.at(id);
        std::string key = "(" + std::to_string(op[0]) + qualifiers(id);
        const auto child = [&](Word value) { return type(value, depth + 1); };
        switch (op[0]) {
        case SpvOpTypeBool: case SpvOpTypeInt: case SpvOpTypeFloat: case SpvOpTypeSampler:
            key += values(op, 2); break;
        case SpvOpTypeVector: case SpvOpTypeMatrix: case SpvOpTypeImage:
        case SpvOpTypeSampledImage: case SpvOpTypeRuntimeArray:
            key += child(op.at(2)) + values(op, 3); break;
        case SpvOpTypePointer:
            key += ":" + std::to_string(op.at(2)) + child(op.at(3)); break;
        case SpvOpTypeArray:
            key += child(op.at(2)) + constant(op.at(3), depth + 1); break;
        case SpvOpTypeStruct:
            for (Word i = 2; i < op.size(); ++i) key += qualifiers(id, i - 2) + child(op[i]);
            break;
        default: throw std::invalid_argument("Unsupported SPIR-V interface type");
        }
        return key + ")";
    }
};
} // namespace

bool sameInterface(const std::vector<char>& baseline, const std::vector<char>& candidate) {
    return Interface(baseline).signature == Interface(candidate).signature;
}
} // namespace azurerender::reload
