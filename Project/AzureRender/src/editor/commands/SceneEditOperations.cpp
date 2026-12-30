#include "editor/commands/EditorOperationGroups.hpp"
#include "editor/EditorSession.hpp"
#include "editor/properties/PropertyEditorRegistry.hpp"
#include "animation/ExpressionPose.hpp"
#include "assets/GltfLoader.hpp"
#include "render/RenderSettings.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "runtime/LevelRenderSettings.hpp"
#include "runtime/RenderEnvironmentConfiguration.hpp"
#include "runtime/ColorGradingLutBinding.hpp"
#include "runtime/StudioLightLibrary.hpp"
#include "scene/SceneDescription.hpp"
#include <algorithm>

namespace azurerender::editor_commands {
void registerSceneEdits(EditRegistry& registry, EditorSession& session, const ParameterTypes& types) {
    const auto& [text, boolean, integer, number, vector] = types;
    const DocumentOperations document(registry);

    document("node.create",schema({{"id",text}}),[](auto& c,const auto& a) { c.createNode(a.value("id",std::string())); });
    document("node.add",schema(),[](auto& c,const auto&) {
        const auto parent=c.selectedNode()?c.selectedNode()->id:std::string();
        c.createNode(std::string(),parent);
    });
    registry.add({"node.presets",1,schema(),false,false,false},[&session](EditorContext&,const Json&)->Json{return session.nodePresets().describe();});
    document("node.create-preset",schema({{"preset",text},{"id",text},{"parent",text}},{"preset"}),
        [&session](auto& context,const auto& args){
            session.nodePresets().create(context,args.at("preset").template get<std::string>(),
                args.value("id",std::string()),args.value("parent",std::string()));
        });
    document("node.rename",schema({{"value",text}},{"value"}),[](auto& c,const auto& a) {
        if(!c.selectedNode())throw std::invalid_argument("Rename requires a selected node");
        c.setSelectedNodeName(a.at("value").template get<std::string>());
    });
    document("node.visible",schema({{"value",boolean}},{"value"}),[](auto& c,const auto& a) { c.setSelectedNodeVisible(a.at("value").template get<bool>()); });
    document("node.prefab-source",schema({{"value",text}},{"value"}),[](auto& c,const auto& a) { c.setSelectedNodePrefab(a.at("value").template get<std::string>()); });
    document("node.instance",schema({{"value",text}},{"value"}),[](auto& c,const auto& a) { c.setSelectedNodeInstance(a.at("value").template get<std::string>()); });
    document("node.child",schema({{"parent",integer}},{"parent"}),[](auto& c,const auto& a) { c.addChildNode(a.at("parent").template get<std::size_t>()); });
    document("node.remove",schema({{"index",integer}},{"index"}),[](auto& c,const auto& a) { c.removeNode(a.at("index").template get<std::size_t>()); });
    document("node.duplicate",schema(),[](auto& c,const auto&) { c.duplicateSelection(); });
    document("node.reparent",schema({{"id",text},{"parent",text}},{"id","parent"}),[](auto& c,const auto& a){c.reparentNode(a.at("id").template get<std::string>(),a.at("parent").template get<std::string>());});
    document("node.move",schema({{"ids",{{"type","array"},{"items",text}}},{"parent",text},{"before",text}},{"ids","parent"}),[](auto& c,const auto& a){c.moveNodes(a.at("ids").template get<std::vector<std::string>>(),a.at("parent").template get<std::string>(),a.value("before",std::string()));});
    document("node.delete",schema(),[](auto& c,const auto&) { c.deleteSelection(); });
    registry.add({"selection.click",1,schema({{"id",text},{"ctrl",boolean},{"shift",boolean},{"visible",{{"type","array"},{"items",text}}}},{"id"}),false,false,false},[&session](EditorContext&,const Json& a)->Json {
        session.selection().click(a.at("id").get<std::string>(),a.value("ctrl",false),a.value("shift",false),a.value("visible",std::vector<std::string>{}));return nullptr;
    });
    registry.add({"viewport.gizmo-begin",1,schema({{"space",text},{"pivot",text}}),false,false,true},[&session](EditorContext& c,const Json& a)->Json {
        return session.gizmo().begin({a.value("space",c.gizmoSpace()==EditorContext::GizmoSpace::World?std::string("world"):std::string("local")),
            a.value("pivot",c.gizmoPivot()==EditorContext::GizmoPivot::Active?std::string("active"):std::string("bounds"))});
    });
    registry.add({"viewport.gizmo-update",1,schema({{"matrix",{{"type","array"},{"minItems",16},{"maxItems",16},{"items",number}}}},{"matrix"}),true,false,true},[&session](EditorContext&,const Json& a)->Json {
        session.gizmo().update({a.at("matrix").get<internal::Matrix4>()});return nullptr;
    });
    registry.add({"viewport.gizmo-commit",1,schema(),false,false,true},[&session](EditorContext&,const Json&)->Json {session.gizmo().commit();return nullptr;});
    registry.add({"viewport.gizmo-cancel",1,schema(),true,false,true},[&session](EditorContext&,const Json&)->Json {session.gizmo().cancel();return nullptr;});
    registry.add({"viewport.gizmo-options",1,schema({{"space",text},{"pivot",text}}),false,false,true},[&session](EditorContext& c,const Json& a)->Json {
        if(session.gizmo().active())throw EditRejection("Finish the active gizmo drag before changing its options");
        if(a.empty())throw EditRejection("Gizmo options require a coordinate space or pivot");
        const auto space=a.value("space",c.gizmoSpace()==EditorContext::GizmoSpace::World?std::string("world"):std::string("local"));
        const auto pivot=a.value("pivot",c.gizmoPivot()==EditorContext::GizmoPivot::Active?std::string("active"):std::string("bounds"));
        if(space!="world"&&space!="local")throw EditRejection("Unknown coordinate space");
        if(pivot!="active"&&pivot!="bounds")throw EditRejection("Unknown gizmo pivot");
        c.setGizmoSpace(space=="world"?EditorContext::GizmoSpace::World:EditorContext::GizmoSpace::Local);
        c.setGizmoPivot(pivot=="active"?EditorContext::GizmoPivot::Active:EditorContext::GizmoPivot::Bounds);
        return nullptr;
    });
    document("node.place",schema({{"resource",text},{"id",text}},{"resource"}),[](auto& c,const auto& a) {
        c.placeResource(a.at("resource").template get<std::string>(),a.value("id",std::string()));
    });
    document("asset.place",schema({{"asset",text},{"origin",vector},{"direction",vector},{"fallbackHeight",number},{"fallbackDistance",number}},{"asset","origin","direction"}),[&session](auto& c,const auto& a){c.placeAssetAt(a.at("asset").template get<std::string>(),session.placementPosition(a));});

    document("prefab.place",schema({{"asset",text},{"instance",text}},{"asset","instance"}),[](auto& c,const auto& a) {
        c.placePrefab(a.at("asset").template get<std::string>(),a.at("instance").template get<std::string>());
    });
    document("node.transform",schema({{"translation",vector},{"rotation",vector},{"scale",vector}}),[](auto& c,const auto& a) {
        if(a.empty()||!c.selectedNode())throw std::invalid_argument("Transform requires fields and selection");
        for(const auto& field:a.items())runtimeComponentRegistry().validateWrite("azure.transform",field.key(),field.value());
        if(a.contains("scale"))for(const auto& value:a.at("scale"))
            if(value.template get<float>()==0)throw std::invalid_argument("Transform scale must be nonzero");
        if(a.contains("translation"))c.setGizmoTranslation(a.at("translation").template get<std::array<float,3>>());
        if(a.contains("rotation"))c.setGizmoRotation(a.at("rotation").template get<std::array<float,3>>());
        if(a.contains("scale"))c.setGizmoScale(a.at("scale").template get<std::array<float,3>>());
    });
    document("component.add",schema({{"type",text}},{"type"}),[](auto& c,const auto& a) { c.addGameplayComponent(a.at("type").template get<std::string>()); });
    document("component.remove",schema({{"type",text}},{"type"}),[](auto& c,const auto& a){c.removeGameplayComponent(a.at("type").template get<std::string>());});
    document("component.reset-field",schema({{"type",text},{"field",text}},{"type","field"}),[](auto& c,const auto& a){c.resetComponentField(a.at("type").template get<std::string>(),a.at("field").template get<std::string>());});
    document("component.field",schema({{"type",text},{"field",text},{"value",Json::object()}},{"type","field","value"}),[](auto& c,const auto& a) {
        c.setComponentField(a.at("type").template get<std::string>(),a.at("field").template get<std::string>(),a.at("value"));
    });
    document("component.fields",schema({{"type",text},{"values",Json::object()}},{"type","values"}),[](auto& c,const auto& a){c.setComponentFields(a.at("type").template get<std::string>(),a.at("values"));});
    auto expressionAsset=[](EditorContext& c){
        if(!c.selectedNode())throw std::invalid_argument("Expression editing requires a selected node");
        const auto& id=c.selectedNode()->resourceId;
        const auto resource=std::find_if(c.scene().resources.begin(),c.scene().resources.end(),[&](const auto& r){return r.id==id;});
        if(resource==c.scene().resources.end())throw std::invalid_argument("Expression requires a model resource");
        return loadGltfAsset(resource->path.u8string());
    };
    document("animation.expression.apply",schema({{"preset",Json::object()},{"weight",number}},{"preset"}),[expressionAsset](auto& c,const auto& a){
        const auto preset=expressionPoseFromJson(a.at("preset"));const auto weight=a.value("weight",1.F);const auto asset=expressionAsset(c);
        static_cast<void>(applyExpressionPose(asset,bindAnimationPose(asset),preset,weight));
        c.setComponentFields("azure.animator",{{"expression",expressionPoseToJson(preset).dump()},{"expressionWeight",weight}});
    });
    document("animation.expression.clear",schema(),[](auto& c,const auto&){c.setComponentField("azure.animator","expression","");});
    document("animation.expression.weight",schema({{"weight",number}},{"weight"}),[](auto& c,const auto& a){c.setComponentField("azure.animator","expressionWeight",a.at("weight"));});
    document("animation.morph.set",schema({{"targetId",text},{"weight",number}},{"targetId","weight"}),[expressionAsset](auto& c,const auto& a){
        const auto asset=expressionAsset(c);const auto id=a.at("targetId").template get<std::string>();std::size_t target=0;bool found=false;
        for(const auto& range:asset.morphRanges)for(std::size_t i=0;i<range.targets.size();++i)if(range.targets[i].name==id){
            if(found&&target!=i)throw std::invalid_argument("Morph ID has inconsistent indices across nodes");target=i;found=true;
        }
        if(!found)throw std::invalid_argument("Unknown morph target ID: "+id);
        const auto data=c.componentData(c.selectedNode()->id,"azure.animator");auto weights=morphOverridesFromJson(data.value("morphOverrides",std::string()));
        if(weights.empty()){weights.resize(asset.morphTargetCount,0);if(!weights.empty())weights[0]=data.value("morph0",0.F);if(weights.size()>1)weights[1]=data.value("morph1",0.F);}
        weights.resize(std::max(weights.size(),target+1),0);weights[target]=a.at("weight").template get<float>();
        const auto serialized=Json{{"schemaVersion",1},{"weights",weights}}.dump();static_cast<void>(morphOverridesFromJson(serialized));c.setComponentField("azure.animator","morphOverrides",serialized);
    });
    const auto ownerList=Json{{"type","array"},{"items",text},{"minItems",1},{"maxItems",4096}};
    document("component.batch-field",schema({{"nodes",ownerList},{"type",text},{"field",text},{"value",Json::object()},{"axis",integer},{"reset",boolean}},{"nodes","type","field"}),[](auto& c,const auto& a){PropertyEditorRegistry::apply(c,a);});
    registry.add({"reference.begin",1,schema({{"nodes",ownerList},{"type",text},{"field",text}},{"nodes","type","field"}),false,false,true},[&session](EditorContext& c,const Json& a)->Json {session.references().begin(c,a);return nullptr;});
    registry.add({"reference.deliver",1,schema({{"kind",text},{"id",text}},{"kind","id"}),true,true,true},[&session](EditorContext& c,const Json& a)->Json {session.references().deliver(c,session.context().documentVersion(),a.at("kind").get<std::string>(),a.at("id").get<std::string>());return nullptr;});
    registry.add({"reference.cancel",1,schema(),false,false,false},[&session](EditorContext&,const Json&)->Json {session.references().cancel();return nullptr;});

    document("render.settings",schema({{"values",Json::object()}},{"values"}),[](auto& c,const auto& a) {
        auto settings=c.renderSettings();const auto& fields=a.at("values");const auto known=encodeLevelRenderSettings(settings);
        if(!fields.is_object())throw std::invalid_argument("Render settings require an object");
        for (const auto& field : fields.items()) {
            const auto& key = field.key();
            if (!known.contains(key) && key != "worldEnvironment" && !isPostControl(key) && key != "pipelineId" && key != "featureIds" && key != "shadowCascadeFractions")
                throw std::invalid_argument("Unknown render setting: " + key);
        }
        decodeLevelRenderSettings(settings,fields);
        if (fields.contains("worldEnvironment")) resolveStudioLight(settings.sky.world);
        if(fields.contains("gradeLut"))resolveColorGradingLutSettings(settings.grade.lut,c.isProject()?&c.assets():nullptr,c.scenePath().parent_path());
        c.beginEdit();c.renderSettings()=settings;
    });
    registry.add({"render.environment.describe",1,schema(),false,false,false},
        [](EditorContext&,const Json&) { return describeRenderEnvironment(); });
    registry.add({"render.environment.list",1,schema(),false,false,false},
        [](EditorContext&,const Json&) {
            auto lights = Json::array();
            for (const auto& light : StudioLightLibrary::installed().entries())
                lights.push_back({{"id",light.id},{"name",light.name},{"title",light.title},
                                  {"group",light.group},{"width",light.width},{"hdr",light.hdr},
                                  {"source",light.url},{"license",light.license},{"author",light.author}});
            return lights;
        });
    document("render.preset",schema({{"value",integer}},{"value"}),[](auto& c,const auto& a) {
        const auto value=a.at("value").template get<unsigned>();if(value>4)throw std::invalid_argument("Unknown showcase preset");
        c.beginEdit();applyShowcasePresetLook(c.renderSettings(),value);
    });
    registry.add({"node.select",1,schema({{"id",text},{"index",integer},{"indices",{{"type","array"},{"items",integer}}}}),false,true,false},
        [](EditorContext& c,const Json& a)->Json {
            if(a.size()!=1)throw EditRejection("Selection requires one identity or index collection");
            if(a.contains("id")) {
                const auto id=a.at("id").get<std::string>();const auto& nodes=c.scene().nodes;
                const auto found=std::find_if(nodes.begin(),nodes.end(),[&](const auto& node) { return node.id==id; });
                if(found==nodes.end())throw std::invalid_argument("Unknown selected node: "+id);
                c.selectNode(static_cast<std::size_t>(found-nodes.begin()));
            }else if(a.contains("indices"))c.selectNodes(a.at("indices").get<std::vector<std::size_t>>());
            else c.selectNode(a.at("index").get<std::size_t>());
            return nullptr;
        });
}
} // namespace azurerender::editor_commands
