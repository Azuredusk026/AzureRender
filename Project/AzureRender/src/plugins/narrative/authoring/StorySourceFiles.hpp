#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <vector>

namespace azurerender {
class EditorContext;
namespace narrative { class NarrativeCommandRegistry; }
namespace lua_data { struct ModuleBudget; }
struct ScriptDatasetSnapshot;

namespace story::source {
struct Module {
    std::string reference;
    std::filesystem::path path;
    bool operator==(const Module& other) const noexcept {
        return reference==other.reference && path==other.path;
    }
};
struct Binding {
    std::filesystem::path table, layers;
    std::string reference, layersReference, asset;
    Module manifest, commands, stage, gameplay;
    std::filesystem::path view;
    std::vector<Module> modules;
    bool sameRoot(const Binding& other) const noexcept {
        return asset==other.asset && table==other.table && layers==other.layers && reference==other.reference &&
               layersReference==other.layersReference && manifest==other.manifest && commands==other.commands &&
               stage==other.stage && gameplay==other.gameplay && view==other.view;
    }
    bool operator==(const Binding& other) const noexcept {
        return sameRoot(other) && modules==other.modules;
    }
};

// History shares the unchanged chapter bytes. A split changes the module
// list but preserves the identity of the table, manifest and layered scene.
inline constexpr std::size_t sceneByteLimit = 8 * 1024 * 1024;
using Bytes = std::shared_ptr<const std::string>;
struct Files {
    Binding binding;
    Bytes table, layers, manifest, commands, stage, gameplay;
    std::vector<Bytes> modules;
    bool operator==(const Files&) const noexcept;
};

// Mount resolution and file replacement belong to the editor thread.
// Background probes operate only on captured physical paths and bytes.
Binding resolve(const EditorContext&, const std::string& asset = {});
Files read(Binding, const Files* previous = nullptr);
std::shared_ptr<const narrative::NarrativeCommandRegistry> commandCatalog(const Files&);
Bytes readSkin(const std::filesystem::path& directory, const std::string& name);
Bytes readTable(const EditorContext&, const std::string& reference);
nlohmann::json parse(const std::string& dataset);
std::string encode(nlohmann::json document, bool formatted);
nlohmann::json assemble(const Files&, lua_data::ModuleBudget* sharedBudget = nullptr,
                        nlohmann::json* positions = nullptr);
Files distribute(const Files&, nlohmann::json document);
Files split(const EditorContext&, const Files&, const nlohmann::json& document);
ScriptDatasetSnapshot snapshot(const Files&, const nlohmann::json& preview);
void verify(const EditorContext&, const Files& expected);
void publishNew(const std::filesystem::path&, std::string bytes, const std::function<void()>& finish);
void replace(const EditorContext&, const Files& expected, const Files& next, bool removingLayers);
} // namespace story::source
} // namespace azurerender
