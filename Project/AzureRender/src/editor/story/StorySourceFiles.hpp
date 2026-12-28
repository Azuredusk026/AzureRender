#pragma once

#include <filesystem>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <string>

namespace azurerender {
class EditorContext;

namespace story::source {
struct Binding {
    std::filesystem::path table, layers;
    std::string reference;
    bool operator==(const Binding& other) const noexcept {
        return table == other.table && layers == other.layers && reference == other.reference;
    }
};

// History checkpoints share raw, immutable file contents and never retain a
// compiled graph, an asset database or GPU resources.
using Bytes = std::shared_ptr<const std::string>;
struct Files {
    Binding binding;
    Bytes table, layers;
    bool operator==(const Files&) const noexcept;
};

// Resolve on the editor thread. Only the bounded read and parse work is shared
// with background probes. No working-directory fallback for asset references.
Binding resolve(const EditorContext&);
Files read(Binding, const Files* previous = nullptr);
nlohmann::json parse(const std::string& dataset);
std::string encode(nlohmann::json document, bool formatted);
void verify(const EditorContext&, const Files& expected);
void replace(const EditorContext&, const Files& expected, const std::string& next);
} // namespace story::source
} // namespace azurerender
