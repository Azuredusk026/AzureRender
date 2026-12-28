#include "editor/commands/EditorOperationGroups.hpp"
#include "editor/EditorSession.hpp"
#include "editor/content/AssetCatalog.hpp"
#include "assets/AssetFormatRegistry.hpp"
#include "runtime/AssetTypeRegistry.hpp"
#include "platform/PathSelection.hpp"
#include <algorithm>

namespace azurerender::editor_commands {
void registerContentEdits(EditRegistry& registry, EditorSession& session, const ParameterTypes& types) {
    const auto& [text, boolean, integer, number, vector] = types;

    const auto fileArgs=schema({{"asset",text},{"assets",{{"type","array"},{"items",text}}},{"destination",text},{"name",text},{"parent",text},{"values",Json::object()},{"referencePolicy",text},{"includeDependencies",boolean},{"dryRun",boolean},{"planId",text}});
    for(const auto* operation:{"content.create-directory","asset.move","asset.rename","asset.duplicate","asset.delete","texture.settings"}) {
        registry.add({operation,1,fileArgs,true,false,true},[&session,operation](EditorContext&,const Json& a)->Json {
            if(a.contains("planId"))return session.applyContent(a.at("planId").get<std::string>());
            session.contentDirectories().cancelRefresh();
            auto request=a;request.erase("dryRun");request["operation"]=operation;
            auto plan=session.content().plan(request);if(a.value("dryRun",false))return plan;
            return session.applyContent(plan.at("id").get<std::string>());
        });
    }
    registry.add({"content.undo",1,schema(),true,false,true},[&session](EditorContext&,const Json&)->Json{session.undoContent();return nullptr;});
    registry.add({"content.redo",1,schema(),true,false,true},[&session](EditorContext&,const Json&)->Json{session.redoContent();return nullptr;});
    registry.add({"content.discard",1,schema({{"planId",text}},{"planId"}),false,false,false},[&session](EditorContext&,const Json& a)->Json{session.content().discard(a.at("planId").get<std::string>());return nullptr;});
    const auto textureImportSchema=schema({{"schemaVersion",{{"type","integer"},{"minimum",1},{"maximum",1}}},
        {"usage",text},{"colorSpace",text},{"filter",text},{"wrapU",text},{"wrapV",text},{"mipPolicy",text},{"mipFilter",text},
        {"anisotropy",{{"type","number"},{"minimum",1},{"maximum",16}}},
        {"mipBias",{{"type","number"},{"minimum",-16},{"maximum",16}}}});
    registry.add({"asset.reimport",1,schema({{"asset",text},{"settings",schema({{"texture",textureImportSchema}})},{"baseFingerprint",text}},{"asset","settings","baseFingerprint"}),false,false,true},[&session](EditorContext&,const Json& a)->Json{return {{"task",session.startReimport(a)}};});
    registry.add({"texture.describe",1,schema({{"assets",{{"type","array"},{"items",text}}}},{"assets"}),false,false,false},[&session](EditorContext&,const Json& a)->Json{return session.content().textureSettings(a.at("assets").get<std::vector<std::string>>());});
    registry.add({"asset.inspect",1,schema({{"asset",text}},{"asset"}),false,false,false},[&session](EditorContext& context,const Json& a)->Json {
        auto result=session.content().inspect(a.at("asset").get<std::string>());const auto id=result.at("id").get<std::string>();
        const auto active=context.assets().records().find(id);
        result["activeChanged"]=active==context.assets().records().end()||std::to_string(active->second.fingerprint)!=result.at("fingerprint");return result;
    });
    registry.add({"asset.dependencies",1,schema({{"asset",text},{"direction",text}},{"asset"}),false,false,false},[&session](EditorContext&,const Json& a)->Json{return session.content().dependencies(a.at("asset").get<std::string>(),a.value("direction",std::string("forward")));});
    registry.add({"asset.formats",1,schema({{"asset",text},{"node",text}}),false,false,false},[](EditorContext& context,const Json& a)->Json {
        Json result=Json::array();
        const auto domainFilter=a.contains("asset")?assetFormatRegistry().detect(context.assets().resolveReference(a.at("asset"))).domain:AssetDomain::Model;
        for(const auto& pair:assetFormatRegistry().formats()) {
            const auto& f=pair.second;
            if((a.contains("asset")||a.contains("node"))&&(f.domain!=domainFilter||!f.canWrite))continue;
            const auto domain=f.domain==AssetDomain::Model?"model":f.domain==AssetDomain::Image?"image":"audio";
            result.push_back({{"id",f.id},{"label",f.label},{"domain",domain},{"extensions",f.extensions},
                {"read",f.canRead},{"write",f.canWrite},{"transformsSource",f.transformsSource},{"features",f.features},{"settingsVersion",f.settingsVersion},{"generatorVersion",f.generatorVersion},{"exportSettings",f.exportSettingsSchema}});
        }
        return result;
    });
    registry.add({"asset.export-plan",1,schema({{"asset",text},{"node",text},{"format",text},{"destination",text},{"settings",{{"type","object"},{"additionalProperties",true}}},{"settingsVersion",integer}},{"format","destination"}),false,false,true},[&session](EditorContext&,const Json& a)->Json{return session.planExport(a);});
    registry.add({"asset.export",1,schema({{"plan",text},{"replace",boolean}},{"plan"}),false,false,true},[&session](EditorContext&,const Json& a)->Json{return {{"task",session.startExport(a.at("plan"),a.value("replace",false))}};});
    registry.add({"assets.catalog",1,schema({{"type",text}}),false,false,false},[](EditorContext& c,const Json& a)->Json{return assetCatalog(c,a.value("type",std::string()));});
    registry.add({"content.directory",1,schema({{"mount",text},{"path",text},{"type",text},{"search",text},{"refresh",boolean}}),false,false,false},[&session](EditorContext& c,const Json& a)->Json{
        auto& directories=session.contentDirectories();if(a.value("refresh",false))directories.refresh(c);
        return directories.describe(*directories.snapshot(c,a.value("mount",std::string()),a.value("path",std::string()),a.value("type",std::string()),a.value("search",std::string())));
    });
    registry.add({"asset.open",1,schema({{"asset",text}},{"asset"}),false,false,false},[&session](EditorContext& c,const Json& a)->Json{
        const auto asset=a.at("asset").get<std::string>();
        if(!c.isProject())throw EditRejection("Asset opening requires a project");
        const auto found=c.assets().records().find(asset);if(found==c.assets().records().end())throw EditRejection("Unknown asset");
        const auto* type=assetTypeRegistry().classify(found->second.path);if(!type)throw EditRejection("Unknown asset type");
        return session.assetEditors().open(type->id,asset);
    });
    registry.add({"path.history",1,schema({{"purpose",text}},{"purpose"}),false,false,false},[&session](EditorContext&,const Json& a)->Json{return session.pathHistory().directories(a.at("purpose").get<std::string>());});
    registry.add({"path.reveal",1,schema({{"path",text}},{"path"}),false,false,false},[](EditorContext&,const Json& a)->Json{revealPath(std::filesystem::u8path(a.at("path").get<std::string>()));return nullptr;});
    registry.add({"path.remember",1,schema({{"purpose",text},{"path",text},{"directory",boolean}},{"purpose","path"}),false,false,false},[&session](EditorContext&,const Json& a)->Json{
        session.pathHistory().remember(a.at("purpose").get<std::string>(),std::filesystem::u8path(a.at("path").get<std::string>()),a.value("directory",false));session.savePathHistory();return nullptr;
    });
    registry.add({"path.choose",1,schema({{"purpose",text},{"title",text},{"directory",boolean},{"extensions",{{"type","array"},{"items",text}}}},{"purpose"}),false,false,true},[&session](EditorContext&,const Json& a)->Json{
        const auto purpose=a.at("purpose").get<std::string>();const auto history=session.pathHistory().directories(purpose);
        PathSelectionRequest request;request.title=a.value("title",std::string("Select path"));request.directory=a.value("directory",false);request.extensions=a.value("extensions",std::vector<std::string>{});
        if(!history.empty())request.initialDirectory=std::filesystem::u8path(history.front());
        const auto result=choosePath(request);if(!result.diagnostic.empty())throw EditRejection(result.diagnostic);
        if(result.cancelled)return {{"cancelled",true}};
        session.pathHistory().remember(purpose,result.path,request.directory);session.savePathHistory();return {{"cancelled",false},{"path",result.path.u8string()}};
    });
}
} // namespace azurerender::editor_commands
