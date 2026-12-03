#include "SceneImportService.hpp"
#include "editor/EditorSession.hpp"
#include "editor/commands/EditTransaction.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "runtime/PhysicsWorld.hpp"
#include "runtime/physics/PhysicsShapeFactory.hpp"
#include "assets/AssetTransfer.hpp"
#include "assets/geometry/SurfaceCoverage.hpp"
#include "scene/SceneDescription.hpp"
#include <algorithm>
#include <atomic>
#include <future>
#include <fstream>
#include <cmath>
#include <set>
namespace azurerender {
namespace {
using Json=nlohmann::json;
std::string portable(const EditorContext& context,const std::filesystem::path& path){
 const auto resolved=std::filesystem::weakly_canonical(path);
 for(const auto& [name,mount]:context.project().mounts){const auto relative=resolved.lexically_relative(std::filesystem::weakly_canonical(mount));if(!relative.empty()&&*relative.begin()!="..")return name+":/"+relative.generic_u8string();}
 throw EditRejection("Place the complete scene exchange package inside a project asset mount before import");
}
Json nodeTable(const Json& document){auto table=Json::object();for(const auto& node:document.at("nodes"))table[node.at("id").get<std::string>()]=node;return table;}
struct ResidualPlan {
    ResidualBatch pieces;
    std::map<std::string,CollisionMesh> local;
    std::map<std::filesystem::path,std::string> inputs;
};
Json inspectCoverage(EditorContext& context,const Json& args,ResidualPlan* plan=nullptr) {
    if (!context.isProject()) throw EditRejection("Mesh coverage requires an open project");
    const auto level=context.levelDocument();
    const auto& nodes=context.scene().nodes;
    std::size_t cycles=0;
    auto worlds=scene::resolveNodeWorldTransforms(context.scene().renderDescription(),&cycles);
    if(cycles) throw EditRejection("Cannot inspect cyclic mesh placement");
    std::map<std::string,std::size_t> indices;
    for(std::size_t i=0;i<nodes.size();++i)indices.emplace(nodes[i].id,i);
    auto documents=nodeTable(level);
    std::map<std::string,std::string> resources;
    for(const auto& r:level.at("resources"))resources.emplace(r.at("id").get<std::string>(),r.at("asset").get<std::string>());
    const auto resolver=collisionMeshAssets(context.assets());
    std::map<std::string,CollisionMesh> models;
    std::size_t faces=0;
    auto collect=[&](const Json& ids,bool body) {
        if(ids.size()>256)throw EditRejection("Mesh coverage selection exceeds 256 nodes");
        std::set<std::string> unique;
        std::vector<SurfaceMesh> meshes;
        for(const auto& value:ids){
            const auto id=value.get<std::string>();
            if(!indices.count(id) || !unique.insert(id).second)throw EditRejection("Unknown or repeated mesh coverage node: "+id);
            const auto i=indices.at(id);
            std::string asset;
            if(body){
                const auto& parts=documents.at(id).at("components");
                if(!parts.contains("azure.rigid-body"))throw EditRejection("Reference lacks a mesh collider: "+id);
                const auto& rigid=parts.at("azure.rigid-body").at("data");
                if(rigid.value("shape",std::string{})!="mesh" || rigid.value("dynamic",false) || rigid.value("kinematic",false) || rigid.value("trigger",false))
                    throw EditRejection("Reference requires a static blocking mesh: "+id);
                asset=rigid.at("mesh");
            }else{
                if(!resources.count(nodes[i].resourceId))throw EditRejection("Candidate lacks a visual model: "+id);
                asset=resources.at(nodes[i].resourceId);
            }
            if(!models.count(asset)){
                if(std::filesystem::file_size(context.assets().resolveReference(asset))>32*1024*1024)
                    throw EditRejection("Mesh coverage model exceeds 32 MiB: "+asset);
                if(plan){
                    const auto file=context.assets().resolveReference(asset);
                    plan->inputs.emplace(file,assetTransferFingerprint(file));
                }
                models.emplace(asset,resolver(asset));
            }
            const auto& local=models.at(asset);
            faces+=local.size();
            if(faces>200000)throw EditRejection("Mesh coverage exceeds 200000 input triangles");
            SurfaceMesh mesh{id,asset,{}};
            mesh.faces.reserve(local.size());
            const auto& matrix=worlds.at(i);
            for(const auto& tri:local){
                SurfaceTriangle placed;
                for(int j=0;j<3;++j)for(int axis=0;axis<3;++axis){
                    double x=matrix[12+axis];
                    for(int k=0;k<3;++k)x+=static_cast<double>(matrix[4*k+axis])*tri[j][k];
                    placed[j][axis]=x;
                }
                mesh.faces.push_back(placed);
            }
            meshes.push_back(std::move(mesh));
        }
        return meshes;
    };
    auto candidates=collect(args.at("nodes"),false);
    auto refs=collect(args.at("references"),true);
    if(candidates.empty())throw EditRejection("Select at least one visual mesh");
    if(plan)plan->local=std::move(models);
    return measureSurfaceCoverage(candidates,refs,args.value("planeTolerance",.001),
        args.value("workLimit",size_t{10000000}),args.value("includePeers",false),plan?&plan->pieces:nullptr);
}
}
Json SceneImportService::apply(EditorContext& context,const SceneImportProposal& proposal){
 if(!context.isProject()||context.scenePath().extension()!=".azurelevel")throw EditRejection("Scene exchange requires a project level document");
 for(const auto& [path,fingerprint]:proposal.sourceFingerprints)if(assetTransferFingerprint(path)!=fingerprint)throw EditRejection("Scene source changed while importing; retry");
 const auto reference=portable(context,proposal.source);auto existing=context.levelDocument();auto imports=existing.value("sceneImports",Json::object());
 const auto key=proposal.sourceId;const auto old=imports.value(key,Json::object());auto mapping=old.value("nodeMap",Json::object());auto resourceMap=old.value("resourceMap",Json::object());
 if(!old.empty()&&old.at("source")!=reference)throw EditRejection("Source ID belongs to another exchange package");
 const auto current=nodeTable(existing);std::set<std::string> oldNodes,oldLights;
 if(!old.empty()){
  for(const auto& [id,baseline]:old.at("baseline").items()){oldNodes.insert(id);if(!current.contains(id)||current.at(id)!=baseline)throw EditRejection("Scene reimport conflict: edited or deleted node "+id);}
  for(const auto& node:context.scene_.nodes)if(!oldNodes.count(node.id)&&oldNodes.count(node.parentId))throw EditRejection("Scene reimport conflict: locally attached child");
  for(const auto& baseline:old.at("lights")){const auto id=baseline.at("id").get<std::string>();oldLights.insert(id);auto found=std::find_if(existing.at("lights").begin(),existing.at("lights").end(),[&](const auto& value){return value.at("id")==id;});if(found==existing.at("lights").end()||*found!=baseline)throw EditRejection("Scene reimport conflict: edited light");}
 }
 // Asset identities are already registered by the project content service.
 // This transaction writes document state only; rejected proposals cannot publish files.
 std::map<std::string,std::string> modelAssets;
 for(const auto& resource:proposal.scene.resources){
  const auto asset=context.assets().idForPath(portable(context,resource.path));if(asset.empty())throw EditRejection("Refresh project assets before scene import");
  if(!resourceMap.contains(resource.id))resourceMap[resource.id]="exchange-resource-"+newDocumentIdentity();
  const auto id=resourceMap.at(resource.id).get<std::string>();auto found=std::find_if(context.scene_.resources.begin(),context.scene_.resources.end(),[&](const auto& item){return item.id==id;});
  if(found==context.scene_.resources.end())context.scene_.resources.push_back({id,"gltf",resource.path});else if(found->path!=resource.path)throw EditRejection("Scene reimport conflict: resource reference changed");
  modelAssets.emplace(resource.id,asset);
  context.resourceReferences_[resource.path]=asset;
 }
 for(const auto& node:proposal.scene.nodes)if(!mapping.contains(node.id))mapping[node.id]="exchange-node-"+newDocumentIdentity();
 context.scene_.nodes.erase(std::remove_if(context.scene_.nodes.begin(),context.scene_.nodes.end(),[&](const auto& node){return oldNodes.count(node.id)!=0;}),context.scene_.nodes.end());
 context.scene_.lights.erase(std::remove_if(context.scene_.lights.begin(),context.scene_.lights.end(),[&](const auto& light){return oldLights.count(light.id)!=0;}),context.scene_.lights.end());
 for(const auto& id:oldNodes)context.components_.erase(id);
 auto activeMap=Json::object();
 std::map<std::string,Json> meshBodies;
 for(auto node:proposal.scene.nodes){const auto sourceId=node.id;node.id=mapping.at(sourceId).get<std::string>();activeMap[sourceId]=node.id;
  if (proposal.automaticMeshNodes.count(sourceId)) {
      auto body=runtimeComponentRegistry().defaults("azure.rigid-body");
      body["data"]["shape"]="mesh";
      body["data"]["mesh"]=modelAssets.at(node.resourceId);
      context.components_[node.id]["azure.rigid-body"]=std::move(body);
  }
  if(!node.parentId.empty())node.parentId=mapping.at(node.parentId).get<std::string>();if(!node.resourceId.empty())node.resourceId=resourceMap.at(node.resourceId).get<std::string>();
  if(const auto components=proposal.components.find(sourceId);components!=proposal.components.end())for(const auto& [type,value]:components->second.items()){
   if (type=="azure.rigid-body") {
       runtimeComponentRegistry().validate(type,value);
       context.components_[node.id][type]=value;
       continue;
   }
   auto fields=runtimeComponentRegistry().defaults(type);fields["data"].update(value.at("data"));context.components_[node.id][type]=std::move(fields);
  }
  const auto installed=context.components_.find(node.id);
  if (installed!=context.components_.end() && installed->second.contains("azure.rigid-body")) {
      const auto& body=installed->second.at("azure.rigid-body");
      if (body.at("data").value("shape",std::string{})=="mesh") meshBodies.emplace(sourceId,body);
  }
  context.scene_.nodes.push_back(std::move(node));
 }
 if (!meshBodies.empty()) {
     RuntimeLifecycle validation;
     validation.loadScene(proposal.scene);
     for (const auto& [id,body]:meshBodies)
         runtimeComponentRegistry().install("azure.rigid-body",validation.world(),validation.entity(id),body);
     PhysicsWorld physics;
     physics.setMeshResolver(collisionMeshAssets(context.assets()));
     physics.validateScene(validation);
 }
 auto lightMap=old.value("lightMap",Json::object());std::set<std::string> importedLights;
 for(auto light:proposal.scene.lights){if(!lightMap.contains(light.id))lightMap[light.id]="exchange-light-"+newDocumentIdentity();light.id=lightMap.at(light.id).get<std::string>();light.nodeId=mapping.at(light.nodeId).get<std::string>();importedLights.insert(light.id);context.scene_.lights.push_back(light);}
 context.refreshMaterialBindings();context.rebuildEntities();context.selectNodes({});
 const auto updated=context.levelDocument();auto baseline=Json::object();for(const auto& node:updated.at("nodes"))for(const auto& [sourceId,id]:activeMap.items()){(void)sourceId;if(node.at("id")==id)baseline[id.get<std::string>()]=node;}
 auto lightBaseline=Json::array();for(const auto& light:updated.at("lights"))if(importedLights.count(light.at("id").get<std::string>()))lightBaseline.push_back(light);
 imports[key]={{"source",reference},{"nodeMap",activeMap},{"resourceMap",resourceMap},{"lightMap",lightMap},{"baseline",baseline},{"lights",lightBaseline},{"diagnostics",proposal.diagnostics}};
 if (proposal.collisionImport) imports[key]["collisionImport"]=*proposal.collisionImport;
 context.sourceLevel_["sceneImports"]=std::move(imports);
 return {{"sourceId",key},{"nodeMap",activeMap},{"resources",proposal.scene.resources.size()},{"diagnostics",proposal.diagnostics}};
}
struct SceneImportService::CollisionPreview {
    Json selection;
    std::map<std::filesystem::path,std::string> inputs;
    CollisionModelReviews models;
};
Json SceneImportService::collisionBindings(EditorContext& context,const Json& args,bool applyChanges) {
    return collisionBindings(context,args,applyChanges,nullptr);
}
Json SceneImportService::collisionBindings(EditorContext& context,const Json& args,bool applyChanges,CollisionPreview* preview) {
    if (!context.isProject() || context.scenePath().extension()!=".azurelevel")
        throw EditRejection("Collision authoring requires a project level");
    const auto path=std::filesystem::u8path(args.at("path").get<std::string>());
    const auto reference=portable(context,path);
    const bool paired=applyChanges && preview && preview->selection==args;
    CollisionPreview review;
    if(paired)std::swap(review,*preview);
    const auto proposal=readCollisionExchange(path,review.models);
    if(paired && review.inputs!=proposal.sourceFingerprints)
        throw EditRejection("Collision preview inputs changed; review the current source");
    const auto policy=proposal.collisionImport.value_or(Json::object());
    if (!policy.contains("includeLayers") && !policy.contains("includeRoots"))
        throw EditRejection("Mark the collision layers or source subtrees before applying a batch");
    const auto doc=context.levelDocument();
    const auto& record=doc.at("sceneImports").at(proposal.sourceId);
    if (record.at("source")!=reference) throw EditRejection("Imported package path changed");
    const auto& mapping=record.at("nodeMap");
    const auto current=nodeTable(doc);
    std::set<std::string> scope;
    if (args.contains("nodes")) {
        for (const auto& id:args.at("nodes"))
            if (!scope.insert(id.get<std::string>()).second) throw EditRejection("Duplicate source selection");
    }
    const auto excluded=policy.value("excludeNodes",std::set<std::string>{});
    const auto covered=policy.value("coveredNodes",std::set<std::string>{});
    std::map<std::string,std::string> assets,levelAssets;
    for (const auto& resource:proposal.scene.resources)
        assets[resource.id]=context.assets().idForPath(portable(context,resource.path));
    for (const auto& resource:doc.at("resources"))
        levelAssets.emplace(resource.at("id").get<std::string>(),resource.at("asset").get<std::string>());
    Json rows=Json::array(),changes=Json::object();
    std::map<std::string,std::set<std::string>> models;
    std::map<std::string,std::size_t> counts;
    constexpr auto body="azure.rigid-body";
    for (const auto& node:proposal.scene.nodes) {
        if (node.resourceId.empty() || (args.contains("nodes") && !scope.erase(node.id))) continue;
        const auto model=assets.at(node.resourceId);
        const auto id=mapping.value(node.id,std::string{});
        const auto authored=proposal.components.find(node.id);
        const bool explicitBody=authored!=proposal.components.end() && authored->second.contains(body);
        const auto classify=[&]() -> std::string {
            if (id.empty() || !current.contains(id)) return "deletedOrUnmapped";
            const auto& draw=current.at(id);
            const auto& parts=draw.at("components");
            const auto& base=record.at("baseline").at(id);
            if (parts.contains(body)) {
                const auto& original=base.at("components");
                if (!original.contains(body) || original.at(body)!=parts.at(body)) return "localBinding";
                return "existing";
            }
            if (covered.count(node.id)) return "covered";
            if (excluded.count(node.id)) return "excluded";
            if (!explicitBody && !proposal.automaticMeshNodes.count(node.id)) return "unselectedOrIneligible";
            const auto resource=levelAssets.find(draw.at("resourceId").get<std::string>());
            if (model.empty() || base.at("components").contains(body)
                || draw.at("resourceId")!=base.at("resourceId") || resource==levelAssets.end() || resource->second!=model)
                return "conflict";
            if (parts.contains("azure.renderable") && !parts.at("azure.renderable").at("data").value("visible",true)) return "excluded";
            for (auto ancestor=id;!ancestor.empty();) {
                const auto& parent=current.at(ancestor);
                const auto& c=parent.at("components");
                if (c.contains("azure.animator") || c.contains("azure.character") || c.contains("azure.script"))
                    return "excluded";
                if (c.contains(body)) {
                    const auto& rigid=c.at(body).at("data");
                    if (rigid.value("dynamic",false) || rigid.value("kinematic",false)) return "excluded";
                }
                ancestor=parent.value("parentId",std::string{});
            }
            auto rigid=runtimeComponentRegistry().defaults(body);
            if (explicitBody) {
                rigid=authored->second.at(body);
                const auto& data=rigid.at("data");
                if (data.value("shape",std::string{})!="mesh" || data.value("dynamic",false) || data.value("kinematic",false)) return "excluded";
            }
            else { rigid["data"]["shape"]="mesh"; rigid["data"]["mesh"]=model; }
            runtimeComponentRegistry().validate(body,rigid);
            changes[id]=std::move(rigid);
            return "bind";
        };
        const auto state=classify();
        rows.push_back({{"source",node.id},{"node",id},{"model",model},{"status",state}});
        ++counts[state];models[state].insert(model);
    }
    if (!scope.empty()) throw EditRejection("Selection contains an unknown or non-mesh source node");
    Json summary=Json::object();
    for (const auto& [state,count]:counts) summary[state]={{"instances",count},{"models",models[state].size()}};
    Json result={{"members",rows},{"summary",summary},{"changes",changes.size()}};
    if (!applyChanges) {
        if(preview)*preview={args,proposal.sourceFingerprints,std::move(review.models)};
        return result;
    }
    if (counts.count("conflict")) throw EditRejection("Local mesh or collision edits conflict; inspect the batch preview");
    for (const auto& [file,fingerprint]:proposal.sourceFingerprints)
        if (assetTransferFingerprint(file)!=fingerprint) throw EditRejection("Collision source changed; retry");
    if (!changes.empty()) {
        for (const auto& [id,rigid]:changes.items()) context.components_[id][body]=rigid;
        RuntimeLifecycle runtime;
        runtime.loadScene(context.scene());
        for (const auto& [id,c]:context.runtimeComponents()) installComponents(runtime.world(),runtime.entity(id),c);
        const auto shapes=inspectCollisionShapes(runtime,collisionMeshAssets(context.assets()));
        result["meshBodies"]=shapes.first;result["distinctShapes"]=shapes.second;
        auto& baseline=context.sourceLevel_["sceneImports"][proposal.sourceId]["baseline"];
        for (const auto& [id,rigid]:changes.items()) baseline[id]["components"][body]=rigid;
        context.rebuildEntities();
    }
    return result;
}
namespace {
double twiceArea(const SurfaceTriangle& t) {
    double sum=0;
    for(int i=0;i<3;++i){
        const auto j=(i+1)%3;
        const double v=(t[1][i]-t[0][i])*(t[2][j]-t[0][j])-(t[2][i]-t[0][i])*(t[1][j]-t[0][j]);
        sum+=v*v;
    }
    return std::sqrt(sum);
}
SurfaceTriangle localTriangle(const ResidualFace& piece,const CollisionMesh& visual) {
    SurfaceTriangle result{};
    const auto& original=visual.at(piece.source);
    for(int j=0;j<3;++j)for(int k=0;k<3;++k){
        double x=0;
        for(int v=0;v<3;++v)x+=piece.weights[j][v]*original[v][k];
        result[j][k]=static_cast<float>(x);
    }
    return result;
}
}
Json SceneImportService::residualBindings(EditorContext& context,const Json& args,bool applyChanges) {
    if(!context.isProject() || context.scenePath().extension()!=".azurelevel")
        throw EditRejection("Residual authoring requires a project level");
    const auto path=std::filesystem::weakly_canonical(std::filesystem::u8path(args.at("path").get<std::string>()));
    const auto reference=portable(context,path);
    const auto proposal=readSceneExchange(path,{},true);
    const auto doc=context.levelDocument();
    const auto& record=doc.at("sceneImports").at(proposal.sourceId);
    if(record.at("source")!=reference)throw EditRejection("Source package has moved");
    const auto current=nodeTable(doc);
    const auto& mapping=record.at("nodeMap");
    const auto policy=proposal.collisionImport.value_or(Json::object());
    auto reserve=args.value("reserve",std::set<std::string>{});
    std::set<std::string> selected;
    for(const auto& key:args.at("nodes"))
        if(!selected.insert(key.get<std::string>()).second)throw EditRejection("Repeated source selection");
    if(selected.empty() || selected.size()>256)throw EditRejection("Select 1 to 256 source draws");
    const bool byFace=args.contains("sourceFaces");
    if(byFace){
        const auto& masks=args.at("sourceFaces");
        if(!masks.is_object() || masks.size()!=selected.size())
            throw EditRejection("Provide one source-face list per selected draw");
        for(const auto& key:selected)
            if(!masks.contains(key) || !masks.at(key).is_array())
                throw EditRejection("Missing source-face list: "+key);
    }
    for(const auto& key:reserve)if(!selected.count(key))throw EditRejection("Reserved node outside selection");
    for(const auto* field:{"excludeNodes","coveredNodes"})
        for(const auto& id:policy.value(field,std::set<std::string>{}))reserve.insert(id);
    constexpr auto body="azure.rigid-body";
    auto targets=Json::array(),refs=Json::array(),rows=Json::array();
    for(const auto& [id,n]:current.items()){
        const auto& parts=n.at("components");
        if(parts.contains(body) && parts.at(body).at("data").value("shape","")=="mesh")refs.push_back(id);
    }
    std::map<std::string,std::string> sourceFor,visualFor,models;
    for(const auto& res:proposal.scene.resources)models[res.id]=context.assets().idForPath(portable(context,res.path));
    const auto overrides=record.value("collisionOverrides",Json::object());
    for(const auto& node:proposal.scene.nodes){
        if(!selected.erase(node.id))continue;
        const auto id=mapping.at(node.id).get<std::string>();
        const auto& draw=current.at(id);
        const auto& base=record.at("baseline").at(id);
        if(reserve.count(node.id)){
            if(byFace && !args.at("sourceFaces").at(node.id).empty())
                throw EditRejection("Reserved draw requires an empty source-face list: "+node.id);
            rows.push_back({{"source",node.id},{"node",id},{"state","reserved"}});
            continue;
        }
        const auto& components=draw.at("components");
        const auto& original=base.at("components");
        const auto authored=proposal.components.find(node.id);
        if(node.resourceId.empty() || draw.at("resourceId")!=base.at("resourceId") ||
           draw.at("resourceId")!=record.at("resourceMap").at(node.resourceId) ||
           !original.contains(body) || !components.contains(body) || authored==proposal.components.end() ||
           !authored->second.contains(body) || authored->second.at(body)!=original.at(body))
            throw EditRejection("An explicit imported collision proxy is required: "+node.id);
        const auto& rigid=components.at(body);
        auto expected=original.at(body);
        if(overrides.contains(id)){
            const auto& owned=overrides.at(id);
            expected["data"]["mesh"]=owned.at("asset");
            if(assetTransferFingerprint(context.assets().resolveReference(owned.at("asset").get<std::string>()))!=owned.at("fingerprint"))
                throw EditRejection("Generated proxy was edited: "+node.id);
        }
        if(rigid!=expected || rigid.at("data").value("shape","")!="mesh")
            throw EditRejection("Local collision override conflicts with update: "+node.id);
        for(auto parent=id;!parent.empty();parent=current.at(parent).value("parentId","")){
            const auto& parts=current.at(parent).at("components");
            if(parts.contains("azure.animator") || parts.contains("azure.character") || parts.contains("azure.script")
                || (parts.contains(body) && (parts.at(body).at("data").value("dynamic",false) ||
                    parts.at(body).at("data").value("kinematic",false))))
                throw EditRejection("Moving subtree cannot receive a residual proxy");
        }
        targets.push_back(id);sourceFor[id]=node.id;visualFor[id]=models.at(node.resourceId);
    }
    if(!selected.empty())throw EditRejection("Unknown residual source draw");
    const auto reserved=rows.size();
    ResidualPlan plan;
    plan.inputs=proposal.sourceFingerprints;
    Json report;
    if(!targets.empty())
        report=inspectCoverage(context,{{"nodes",targets},{"references",refs},{"includePeers",true},{"workLimit",50000000}},&plan);
    std::map<std::string,size_t> assetIndex;
    std::map<std::string,size_t> output;
    size_t bytes=0;
    for(size_t i=0;i<targets.size();++i){
        const auto id=targets[i].get<std::string>();
        const auto& member=report.at("members").at(i);
        if(member.at("model")!=visualFor.at(id))throw EditRejection("Visual model changed since import");
        const auto& visual=plan.local.at(visualFor.at(id));
        std::set<size_t> selectedFaces;
        if(byFace){
            const auto& mask=args.at("sourceFaces").at(sourceFor.at(id));
            if(mask.size()>visual.size())throw EditRejection("Too many source faces");
            for(const auto& face:mask){
                if(!face.is_number_integer() || face.get<uint64_t>()>=visual.size() ||
                   !selectedFaces.insert(face.get<size_t>()).second)
                    throw EditRejection("Invalid or repeated source face: "+sourceFor.at(id));
            }
        }
        const auto old=current.at(id).at("components").at(body).at("data").at("mesh").get<std::string>();
        std::vector<SurfaceTriangle> local;
        for(const auto& tri:plan.local.at(old)){
            SurfaceTriangle t{};
            for(int j=0;j<3;++j)std::copy(tri[j].begin(),tri[j].end(),t[j].begin());
            local.push_back(t);
        }
        const auto first=local.size();
        std::vector<size_t> faces;
        double area=0,largest=0;
        Json witness=nullptr;
        const auto& pieces=plan.pieces.at(i);
        for(size_t begin=0;begin<pieces.size();){
            if(byFace && !selectedFaces.count(pieces[begin].source)){++begin;continue;}
            size_t end=begin;
            const auto start=local.size();
            bool valid=true;
            while(end<pieces.size() && pieces[end].source==pieces[begin].source){
                auto t=localTriangle(pieces[end++],visual);
                if(twiceArea(t)<1e-5)valid=false;
                local.push_back(t);
            }
            if(!valid)local.resize(start);
            else {
                faces.push_back(pieces[begin].source);
                for(size_t j=begin;j<end;++j){
                    const double a=twiceArea(pieces[j].world)*.5;
                    area+=a;
                    if(a>largest){largest=a;witness=pieces[j].world;}
                }
            }
            begin=end;
        }
        const bool changed=local.size()!=first;
        rows.push_back({{"source",sourceFor.at(id)},{"node",id},{"state",changed?"extend":"unchanged"},
            {"addedTriangles",local.size()-first},{"addedM2",area},{"witness",witness},
            {"residualExcludingPeersM2",member.at("nearResidualM2")},{"drawDeferredWorldSliverM2",member.at("deferredWorldSliverM2")}});
        if(!changed)continue;
        const auto gltf=collisionProxyGltf(local,{{"version",1},{"visual",visualFor.at(id)},{"previous",old},
            {"sourceFaces",faces},{"planeMeters",.001}});
        const auto [it,inserted]=assetIndex.emplace(gltf,assetIndex.size());
        if(inserted)bytes+=gltf.size();
        if(bytes>32*1024*1024)throw EditRejection("Residual model output exceeds 32 MiB");
        output[id]=it->second;
    }
    Json inputs=Json::object();
    for(const auto& [file,hash]:plan.inputs)inputs[portable(context,file)]=hash;
    const auto verify=[&]{
        for(const auto& [file,hash]:plan.inputs)
            if(assetTransferFingerprint(file)!=hash)throw EditRejection("Collision input changed during review");
    };
    verify();
    const auto token=documentFingerprint({{"inputs",inputs},{"document",doc},{"members",rows},
        {"sourceFaces",args.value("sourceFaces",Json(nullptr))},{"version",1}});
    Json result={{"members",rows},{"reserved",reserved},{"changes",output.size()},{"assets",assetIndex.size()},{"confirmation",token}};
    if(!applyChanges)return result;
    if(args.at("confirmation")!=token)throw EditRejection("Residual preview is stale; review the current geometry");
    if(output.empty())return result;
    // Each publication owns a new directory. Previous proxies and their consumers remain immutable.
    const auto dir=path.parent_path()/("collision-"+newDocumentIdentity());
    EditTransaction transaction(context);
    auto& edit=transaction.candidate();
    if(!std::filesystem::create_directory(dir))throw EditRejection("Collision output already exists");
    try {
        std::map<size_t,std::filesystem::path> files;
        for(const auto& [text,index]:assetIndex){
            auto file=dir/(std::to_string(index)+".gltf");
            std::ofstream out(file,std::ios::binary);
            out.exceptions(std::ios::badbit|std::ios::failbit);
            out<<text;out.close();
            files[index]=file;
        }
        edit.assets().refresh();
        for(const auto& [id,index]:output){
            const auto& file=files.at(index);
            const auto asset=edit.assets().idForPath(portable(edit,file));
            if(asset.empty())throw EditRejection("Generated proxy has no asset identity");
            edit.components_[id][body]["data"]["mesh"]=asset;
            edit.sourceLevel_["sceneImports"][proposal.sourceId]["collisionOverrides"][id]={
                {"asset",asset},{"fingerprint",assetTransferFingerprint(file)}};
            result["bindings"][id]=asset;
        }
        RuntimeLifecycle runtime;
        runtime.loadScene(edit.scene());
        for(const auto& [id,c]:edit.runtimeComponents())installComponents(runtime.world(),runtime.entity(id),c);
        const auto shapes=inspectCollisionShapes(runtime,collisionMeshAssets(edit.assets()));
        result["meshBodies"]=shapes.first;result["distinctShapes"]=shapes.second;
        edit.rebuildEntities();
        verify();
        transaction.commit({});
    } catch(...) {
        std::filesystem::remove_all(dir);
        throw;
    }
    return result;
}
std::string SceneImportService::start(EditorSession& session,const std::filesystem::path& source){
 if(!session.context_->isProject()||session.playing()||session.building())throw EditRejection("Scene import requires an idle project");
 const auto captured=session.context_;const auto version=captured->documentVersion();const auto assetVersion=captured->assets().version();(void)portable(*captured,source);
 auto cancelled=std::make_shared<std::atomic<bool>>(false);
 auto future=std::make_shared<std::future<SceneImportProposal>>(std::async(std::launch::async,[source,cancelled]{
  return readSceneExchange(source,[cancelled]{return cancelled->load();},true);
 }));
 return session.tasks_->add("scene.import",source.u8string(),{
  []{return .5F;},[future]{return future->wait_for(std::chrono::seconds(0))==std::future_status::ready;},
  [&session,captured,version,assetVersion,cancelled,future]{auto proposal=future->get();if(cancelled->load())throw EditRejection("Scene import cancelled");if(session.context_!=captured||captured->documentVersion()!=version||captured->assets().version()!=assetVersion)throw EditRejection("Scene document or asset database changed while importing; retry");
   EditTransaction transaction(*captured);auto result=apply(transaction.candidate(),proposal);transaction.validate();transaction.commit({});session.assetReloadRequested_=true;return result;
  },[cancelled]{cancelled->store(true);}});
}
void registerSceneImportOperations(EditRegistry& registry,EditorSession& session){
 const Json schema={{"type","object"},{"properties",{{"path",{{"type","string"}}}}},{"required",{"path"}}};
 registry.add({"scene.import",1,schema,true,true,true},[](EditorContext& context,const Json& args){const auto proposal=readSceneExchange(std::filesystem::u8path(args.at("path").get<std::string>()),{},true);return SceneImportService::apply(context,proposal);});
 auto batchSchema=schema;
 const Json ids={{"type","array"},{"items",{{"type","string"}}}};
 const Json coverage={{"type","object"},{"required",{"nodes","references"}},{"properties",{
     {"nodes",ids},{"references",ids},{"includePeers",{{"type","boolean"}}},
     {"planeTolerance",{{"type","number"},{"minimum",0},{"maximum",.01}}},
     {"workLimit",{{"type","integer"},{"minimum",1},{"maximum",50000000}}}}}};
 registry.add({"scene.collision-coverage",1,coverage,false,false,true},[](EditorContext& c,const Json& a){return inspectCoverage(c,a);});
 auto residual=schema;
 residual["required"]={"path","nodes"};
 residual["properties"]["nodes"]=ids;
 residual["properties"]["reserve"]=ids;
 residual["properties"]["sourceFaces"]={{"type","object"},{"additionalProperties",{
     {"type","array"},{"items",{{"type","integer"},{"minimum",0}}},{"uniqueItems",true}}}};
 registry.add({"scene.collision-residual-preview",1,residual,false,false,true},[](EditorContext& c,const Json& a){return SceneImportService::residualBindings(c,a,false);});
 residual["required"].push_back("confirmation");
 residual["properties"]["confirmation"]={{"type","string"}};
 registry.add({"scene.collision-residual-apply",1,residual,true,false,true},[](EditorContext& c,const Json& a){return SceneImportService::residualBindings(c,a,true);});
 batchSchema["properties"]["nodes"]={{"type","array"},{"items",{{"type","string"}}}};
 auto collisionPreview=std::make_shared<SceneImportService::CollisionPreview>();
 registry.add({"scene.collision-preview",1,batchSchema,false,false,true},[collisionPreview](EditorContext& c,const Json& a){return SceneImportService::collisionBindings(c,a,false,collisionPreview.get());});
 registry.add({"scene.collision-apply",1,batchSchema,true,true,true},[collisionPreview](EditorContext& c,const Json& a){return SceneImportService::collisionBindings(c,a,true,collisionPreview.get());});
 registry.add({"scene.import-start",1,schema,false,false,true},[&session](EditorContext&,const Json& args)->Json{return {{"task",SceneImportService::start(session,std::filesystem::u8path(args.at("path").get<std::string>()))}};});
}
}
