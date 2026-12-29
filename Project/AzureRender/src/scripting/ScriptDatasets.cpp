#include "ScriptDatasets.hpp"
#include "runtime/AssetDatabase.hpp"
#include "runtime/LuaLibrarySet.hpp"

#include <fstream>
#include <set>
#include <stdexcept>

namespace azurerender {
using Json=nlohmann::json;

ScriptDatasets::Chunk ScriptDatasets::readChunk(const std::string& reference, const char* extension,std::size_t budget) const {
    const auto path=assets.resolveReference(reference);
    if(extension&&path.extension()!=extension)throw std::invalid_argument("Unexpected Lua asset type: "+reference);
    std::ifstream file(path,std::ios::binary|std::ios::ate);
    if(!file)throw std::runtime_error("Cannot read Lua asset: "+reference);
    const std::streamoff size=file.tellg();
    if(size<0 || static_cast<std::uintmax_t>(size)>budget)
        throw std::runtime_error("Lua asset exceeds byte budget: "+reference);
    std::string result(static_cast<std::size_t>(size),'\0');
    file.seekg(0);
    if(!file.read(result.data(),size) || file.peek()!=std::ifstream::traits_type::eof() || file.bad())
        throw std::runtime_error("Lua asset changed during read: "+reference);
    return {reference,path.generic_u8string(),std::move(result)};
}

Json ScriptDatasets::decode(const TableSource& table,std::size_t& remaining,lua_data::ModuleBudget& budget) {
    auto data=lua_data::parseDataset<>(table.root.code,remaining);
    for (const auto& module : table.modules) {
        try {
            lua_data::mergeModule(data,budget.decode<>(*module.bytes));
        } catch (const std::exception& failure) {
            throw std::invalid_argument(module.reference+": "+failure.what());
        }
    }
    return data;
}

void ScriptDatasets::installPreview(ScriptDatasetSnapshot snapshot) {
    if (previewDataset)
        throw std::logic_error("A dataset preview must be installed once before script evaluation");
    const auto& asset = snapshot.reference;
    if (asset.find(":/") == std::string::npos || asset.find('\0') != std::string::npos ||
        std::filesystem::u8path(asset).extension() != kLuaDataExtension)
        throw std::invalid_argument("Expected a mounted Lua dataset for preview");
    const auto path = assets.resolveReference(asset);
    if (path.extension() != kLuaDataExtension || !std::filesystem::is_regular_file(path))
        throw std::invalid_argument("Preview requires an existing Lua dataset");
    if (snapshot.bytes.size() > lua_data::dataBudget)
        throw std::invalid_argument("Lua preview exceeds the dataset byte budget");
    TableSource table{{std::move(snapshot.reference),path.generic_u8string(),std::move(snapshot.bytes)},{}};
    if (snapshot.modules.size()>256) throw std::invalid_argument("Too many preview modules");
    std::set<std::string> names{table.root.reference};
    for (auto& module : snapshot.modules) {
        const auto file=assets.resolveReference(module.reference);
        if (module.reference.find(":/")==std::string::npos || module.reference.find('\0')!=std::string::npos ||
            file.extension()!=kLuaDataExtension || !std::filesystem::is_regular_file(file) ||
            !names.insert(module.reference).second)
            throw std::invalid_argument("Invalid or repeated preview module");
        table.modules.push_back({std::move(module.reference),file,{},
            std::make_shared<const std::string>(std::move(module.bytes))});
    }
    std::size_t remaining=lua_data::dataValues;
    lua_data::ModuleBudget budget;
    decode(table,remaining,budget);
    previewDataset=std::move(table);
}

ScriptDatasets::Module ScriptDatasets::readModule(const std::string& reference,std::size_t remaining,const Module* cached) const {
    const auto path=assets.resolveReference(reference);
    const auto stamp=std::filesystem::last_write_time(path);
    const auto size=std::filesystem::file_size(path);
    if (size>lua_data::dataBudget || size>remaining)
        throw std::invalid_argument("Lua module exceeds byte budget: "+reference);
    // Periodic probes reuse the immutable bytes when the file identity,
    // timestamp and size match. Explicit reloads always read the bytes.
    if (cached && cached->reference==reference && cached->path==path &&
        cached->modified==stamp && cached->bytes->size()==size) return *cached;
    auto chunk=readChunk(reference,kLuaDataExtension,lua_data::dataBudget);
    if (chunk.code.size()!=size || std::filesystem::last_write_time(path)!=stamp)
        throw std::runtime_error("Lua module changed during read: "+reference);
    return {reference,path,stamp,std::make_shared<const std::string>(std::move(chunk.code))};
}

ScriptDatasets::Sources ScriptDatasets::load(const std::string& librarySet, const Sources* cached) const {
    Sources result;
    if (librarySet.empty()) return result;
    result.manifest=readChunk(librarySet,kLuaLibrarySetExtension).code;
    const auto set=parseLuaLibrarySet(Json::parse(result.manifest));
    std::size_t remaining=lua_data::dataBudget;
    auto moduleBytes=lua_data::moduleBudget;
    for(const auto& table:set.tables) {
        TableSource data;
        if (previewDataset && table.asset==previewDataset->root.reference) {
            // Preview can freeze declared data. It must never add,
            // reorder or redirect the manifest's module references.
            data=*previewDataset;
            if (table.modules.size()!=data.modules.size())
                throw std::invalid_argument("Preview module count changed: "+table.asset);
            for (std::size_t i=0; i<table.modules.size(); ++i) {
                const auto& module=data.modules[i];
                if (module.reference!=table.modules[i] || module.bytes->size()>moduleBytes)
                    throw std::invalid_argument("Preview module does not match manifest: "+module.reference);
                moduleBytes-=module.bytes->size();
            }
        } else {
            data.root=readChunk(table.asset,kLuaDataExtension,remaining);
            const auto* prior=cached && cached->tables.count(table.name) ?
                &cached->tables.at(table.name).modules : nullptr;
            for (const auto& ref : table.modules) {
                const auto i=data.modules.size();
                auto module=readModule(ref,moduleBytes,prior && i<prior->size()?&prior->at(i):nullptr);
                moduleBytes-=module.bytes->size();
                data.modules.push_back(std::move(module));
            }
        }
        if (data.root.code.size()>remaining)
            throw std::runtime_error("Lua library set exceeds the dataset byte budget: "+librarySet);
        remaining-=data.root.code.size();
        result.tables.emplace(table.name,std::move(data));
    }
    result.libraries=set.libraries;
    return result;
}

Json ScriptDatasets::Sources::values() const {
    auto result=Json::object();
    std::size_t remaining=lua_data::dataValues;
    lua_data::ModuleBudget budget;
    for (const auto& [key,table] : tables) result[key]=decode(table,remaining,budget);
    return result;
}
} // namespace azurerender
