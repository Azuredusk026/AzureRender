#include "plugins/narrative/authoring/StorySourceFiles.hpp"
#include "editor/EditorContext.hpp"
#include "plugins/narrative/stages/StoryAsset.hpp"
#include "runtime/IScriptRuntime.hpp"
#include "runtime/LuaDataset.hpp"
#include "runtime/LuaLibrarySet.hpp"

#include <map>
#include <set>
#include <stdexcept>
#include <utility>

namespace azurerender::story::source {
namespace {
using Json = nlohmann::json;

Bytes encoded(Json value, const Bytes& previous) {
    if (previous && parse(*previous)==value) return previous;
    auto bytes=encode(value,true);
    if (bytes.size()>lua_data::dataBudget) bytes=encode(std::move(value),false);
    if (bytes.size()>lua_data::dataBudget)
        throw std::invalid_argument("One chapter exceeds 4 MiB. Move some scenes to another chapter.");
    return std::make_shared<const std::string>(std::move(bytes));
}

template<class Visit>
void eachMember(const Json& chapter, Visit visit) {
    for (const auto& scene : chapter.at("scenes"))
        for (const auto& id : scene.at("nodes")) visit(id.get_ref<const std::string&>());
}

void validatePart(const Json& part) {
    if (!part.is_object() || part.size()!=2 || !part.contains("chapters") || !part.contains("nodes") ||
        !part.at("chapters").is_array() || part.at("chapters").size()!=1 || !part.at("nodes").is_array())
        throw std::invalid_argument("Expected a single chapter and its nodes");
    std::set<std::string> local;
    eachMember(part.at("chapters").front(),[&](const std::string& id) {
        if (!local.insert(id).second) throw std::invalid_argument("Repeated chapter member: "+id);
    });
    for (const auto& node : part.at("nodes")) {
        const auto& id=node.at("id").get_ref<const std::string&>();
        if (!local.erase(id)) throw std::invalid_argument("Node outside its chapter: "+id);
    }
    if (!local.empty()) throw std::invalid_argument("Missing chapter member: "+*local.begin());
}
}

Json assemble(const Files& files, lua_data::ModuleBudget* sharedBudget, Json* positions) {
    if (!files.table) throw std::invalid_argument("Open a Story Asset first.");
    auto result=parse(*files.table);
    if (!files.binding.asset.empty()) return unpackAsset(std::move(result),positions);
    if (files.modules.empty()) return result;
    if (result.contains("nodes") || result.contains("chapters"))
        throw std::invalid_argument("A modular story stores its outline and nodes in the chapter files");
    lua_data::ModuleBudget local;
    auto& budget=sharedBudget ? *sharedBudget : local;
    for (std::size_t i=0; i<files.modules.size(); ++i) {
        try {
            auto part=budget.decode(*files.modules[i]);
            validatePart(part);
            lua_data::mergeModule(result,std::move(part));
        } catch (const std::exception& error) {
            throw std::invalid_argument(files.binding.modules.at(i).reference+": "+error.what());
        }
    }
    return result;
}

Files distribute(const Files& base, Json document) {
    auto result=base;
    const auto count=base.binding.modules.size();
    if (count) {
        auto& chapters=document.at("chapters");
        if (count!=chapters.size()) throw std::invalid_argument("Chapter and module counts must match");
        std::vector<Json> parts(count);
        std::map<std::string,std::size_t> membership;
        for (std::size_t i=0; i<count; ++i) {
            eachMember(chapters.at(i),[&](const std::string& id) {
                if (!membership.emplace(id,i).second) throw std::invalid_argument("Repeated outline member: "+id);
            });
            parts[i]={{"chapters",Json::array({std::move(chapters.at(i))})},{"nodes",Json::array()}};
        }
        for (auto& node : document.at("nodes")) {
            const auto& id=node.at("id").get_ref<const std::string&>();
            const auto member=membership.find(id);
            if (member==membership.end()) throw std::invalid_argument("Unassigned chapter node: "+id);
            parts.at(member->second).at("nodes").push_back(std::move(node));
        }
        document.erase("nodes");
        document.erase("chapters");
        result.modules.resize(count);
        for (std::size_t i=0; i<count; ++i) {
            try { result.modules[i]=encoded(std::move(parts[i]),result.modules[i]); }
            catch (const std::exception& error) {
                throw std::invalid_argument(base.binding.modules[i].reference+": "+error.what());
            }
        }
    }
    result.table=encoded(std::move(document),base.table);
    return result;
}

Files split(const EditorContext& context, const Files& base, const Json& document) {
    if (!base.manifest || document.value("storyVersion",1)!=2 || !base.modules.empty())
        throw std::invalid_argument("Split requires a single-file Story Document v2");
    auto result=base;
    auto manifest=Json::parse(*base.manifest);
    auto references=Json::array();
    const auto& reference=base.binding.reference;
    const auto prefix=reference.substr(0,reference.size()-std::string(kLuaDataExtension).size());
    for (const auto& chapter : document.at("chapters")) {
        const auto filename=prefix+"."+chapter.at("id").get<std::string>()+kLuaDataExtension;
        references.push_back(filename);
        result.binding.modules.push_back({filename,context.project().resolve(filename)});
    }
    for (auto& table : manifest.at("tables")) {
        if (table.at("name")=="story" && table.at("asset")==reference) table["modules"]=references;
    }
    parseLuaLibrarySet(manifest);
    result.manifest=std::make_shared<const std::string>(manifest.dump(2)+"\n");
    if (result.manifest->size()>1024*1024) throw std::invalid_argument("Library set exceeds one MiB");
    return distribute(result,document);
}

ScriptDatasetSnapshot snapshot(const Files& files, const Json& preview) {
    auto header=parse(*files.table);
    header["preview"]=preview;
    ScriptDatasetSnapshot result{files.binding.reference,encode(std::move(header),false),{}};
    for (std::size_t i=0; i<files.modules.size(); ++i)
        result.modules.push_back({files.binding.modules[i].reference,*files.modules[i]});
    return result;
}
} // namespace azurerender::story::source
