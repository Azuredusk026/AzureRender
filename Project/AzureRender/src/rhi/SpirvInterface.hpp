#pragma once

#include <spirv/unified1/spirv.h>
#include <cstdint>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace azurerender::rhi {

// Read only the named interface of compiled, non-stripped modules. Callers
// compare by member name because type and variable IDs are local to a module.
struct SpirvInterface {
    using Word = std::uint32_t;
    using Location = std::pair<Word, Word>;
    using Names = std::map<std::string, Location>;
    Names descriptors;
    Names inputs, outputs;
    std::map<std::string, std::map<std::string, Word>> offsets;
    std::map<std::string, Word> strides;

    explicit SpirvInterface(const std::vector<char>& code) {
        if (code.size() < 5 * sizeof(Word) || code.size() % sizeof(Word))
            throw std::invalid_argument("Truncated SPIR-V module");
        std::vector<Word> words(code.size() / sizeof(Word));
        std::memcpy(words.data(), code.data(), code.size());
        if (words[0] != SpvMagicNumber) throw std::invalid_argument("Invalid SPIR-V header");
        std::map<Word, std::string> names;
        std::map<Location, std::string> fields;
        std::map<Word, Word> arrays, storage, sets, bindings, locations, components, steps;
        std::map<Location, Word> members;
        for (std::size_t at = 5; at < words.size();) {
            const auto count = words[at] >> 16;
            if (!count || count > words.size() - at) throw std::invalid_argument("Invalid SPIR-V instruction");
            const auto* a = words.data() + at;
            const auto name = [&](unsigned start) {
                const auto* first = reinterpret_cast<const char*>(a + start);
                const auto* end = static_cast<const char*>(std::memchr(first, 0, (count - start) * sizeof(Word)));
                if (!end) throw std::invalid_argument("Unterminated SPIR-V name");
                return std::string(first, end);
            };
            switch (a[0] & 0xffffU) {
            case SpvOpName:
                if (count >= 3) names[a[1]] = name(2);
                break;
            case SpvOpMemberName:
                if (count >= 4) fields[{a[1], a[2]}] = name(3);
                break;
            case SpvOpTypeArray:
            case SpvOpTypeRuntimeArray:
                if (count >= 3) arrays[a[1]] = a[2];
                break;
            case SpvOpVariable:
                if (count >= 4) storage[a[2]] = a[3];
                break;
            case SpvOpMemberDecorate:
                if (count >= 5 && a[3] == SpvDecorationOffset) members[{a[1], a[2]}] = a[4];
                break;
            case SpvOpDecorate:
                if (count < 4) break;
                switch (a[2]) {
                case SpvDecorationBinding: bindings[a[1]] = a[3]; break;
                case SpvDecorationDescriptorSet: sets[a[1]] = a[3]; break;
                case SpvDecorationArrayStride: steps[a[1]] = a[3]; break;
                case SpvDecorationLocation: locations[a[1]] = a[3]; break;
                case SpvDecorationComponent: components[a[1]] = a[3]; break;
                }
                break;
            }
            at += count;
        }
        for (const auto& [id, binding] : bindings) {
            if (!sets.count(id)) throw std::invalid_argument("SPIR-V descriptor has no set");
            const auto key = names[id].empty() ? "#" + std::to_string(id) : names[id];
            if (!descriptors.emplace(key, Location{sets.at(id), binding}).second)
                throw std::invalid_argument("Repeated SPIR-V descriptor name " + key);
        }
        for (const auto& [key, offset] : members)
            if (fields.count(key) && names.count(key.first)) offsets[names.at(key.first)][fields.at(key)] = offset;
        for (const auto& [id, step] : steps) {
            if (!arrays.count(id) || !names.count(arrays.at(id))) continue;
            const auto& type = names.at(arrays.at(id));
            if (type.empty()) continue;
            const auto entry = strides.emplace(type, step);
            if (entry.first->second != step) throw std::invalid_argument("Inconsistent SPIR-V array stride " + type);
        }
        for (const auto& [id, location] : locations) {
            if (storage[id] == SpvStorageClassInput) inputs[names.at(id)] = {location, components[id]};
            if (storage[id] == SpvStorageClassOutput) outputs[names.at(id)] = {location, components[id]};
        }
    }
};
} // namespace azurerender::rhi
