#pragma once

#include "runtime/IScriptRuntime.hpp"
#include "runtime/LuaDataset.hpp"
#include <filesystem>
#include <map>
#include <optional>

namespace azurerender {

class AssetDatabase;

// Manifest order, budgets and preview substitutions are shared by all
// script hosts. Decoding data never loads or executes a script.
class ScriptDatasets final {
public:
    explicit ScriptDatasets(AssetDatabase& database) : assets(database) {}
    static constexpr std::size_t sourceBudget = 1024*1024;

    struct Chunk {
        std::string reference, path, code;

        bool operator==(const Chunk& other) const {
            return reference==other.reference && path==other.path && code==other.code;
        }
    };
    struct Module {
        std::string reference;
        std::filesystem::path path;
        std::filesystem::file_time_type modified;
        std::shared_ptr<const std::string> bytes;
        bool operator==(const Module& other) const {
            return reference==other.reference && path==other.path &&
                   (bytes==other.bytes || *bytes==*other.bytes);
        }
    };
    struct TableSource {
        Chunk root;
        std::vector<Module> modules;
        bool operator==(const TableSource& other) const {
            return root==other.root && modules==other.modules;
        }
    };
    struct Sources {
        std::string manifest;
        std::vector<std::string> libraries;
        std::map<std::string,TableSource> tables;

        bool operator!=(const Sources& other) const {
            return manifest!=other.manifest || tables!=other.tables;
        }
        nlohmann::json values() const;
    };

    Sources load(const std::string& librarySet,const Sources* cached=nullptr) const;
    Chunk readChunk(const std::string& name,const char* extension=nullptr,
                    std::size_t budget=sourceBudget) const;
    static nlohmann::json decode(const TableSource&,std::size_t&,lua_data::ModuleBudget&);
    void installPreview(ScriptDatasetSnapshot snapshot);
private:
    AssetDatabase& assets;
    std::optional<TableSource> previewDataset;
    Module readModule(const std::string& name,std::size_t remaining,const Module*) const;
};
} // namespace azurerender
