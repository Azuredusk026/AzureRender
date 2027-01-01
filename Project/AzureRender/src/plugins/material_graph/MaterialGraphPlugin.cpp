#include "MaterialGraphPlugin.hpp"
#include "GraphPanel.hpp"
#include "editor/plugins/EditorPluginContext.hpp"
#include "editor/commands/EditorOperationGroups.hpp"

namespace azurerender::material_graph {
namespace {
GraphDocument& current(EditorSession& s) { return s.documentService<GraphDocument>(); }

void registerCommands(EditRegistry& commands,EditorSession& s) {
    using editor_commands::schema;
    const editor_commands::ParameterTypes t;
    const Json object{{"type","object"},{"additionalProperties",true}};
    commands.add({"mg.describe",1,schema()},[&s](EditorContext&,const Json&){
        return current(s).describe(true);
    });
    commands.add({"mg.create",1,schema({{"destination",t.text}},{"destination"}),false,false,true},
        [&s](EditorContext&,const Json& args) {
            const auto path=args.at("destination").get<std::string>();
            try { return Json{{"asset",Source::create(s,path)}}; }
            catch (const std::exception& e) { report(s,e,path); throw EditRejection(e.what()); }
        });
    const auto dispatch = [&s](const std::string& action) {
        return [&s,action](EditorContext& c,const Json& args) {
            auto& doc = current(s);
            try {
                if (action=="open") doc.open(s,args);
                else if (action=="save") doc.save(s);
                else doc.change(c,action,args);
                return doc.describe(true);
            } catch (const std::exception& e) {
                doc.error=e.what();
                report(s,e,doc.source().asset);
                throw EditRejection(e.what());
            }
        };
    };
    commands.add({"mg.open",1,schema({{"asset",t.text},{"create",t.boolean},{"discard",t.boolean}},{"asset"}),
        false,false,true},dispatch("open"));
    commands.add({"mg.save",1,schema(),false,false,true},dispatch("save"));
    const auto edit = [&](const std::string& name,Json props,Json required) {
        props["revision"]=t.integer;
        commands.addSession({"mg."+name,1,schema(props,required),false,false,true},dispatch(name),
            [&s]{return current(s).checkpoint();},{false,name=="patch","",false,"material-graph"});
    };
    const Json axis{{"type","number"},{"minimum",-ui::NodeGraphCanvas::maxPan},{"maximum",ui::NodeGraphCanvas::maxPan}};
    const Json point{{"type","array"},{"minItems",2},{"maxItems",2},{"items",axis}};
    edit("add",{{"kind",t.text},{"fields",object},{"position",point}},{"kind"});
    edit("remove",{{"node",t.integer}},{"node"});
    const Json nodes{{"type","array"},{"minItems",1},{"maxItems",64},{"items",t.integer}};
    edit("remove-many",{{"nodes",nodes}},{"nodes","revision"});
    edit("output",{{"kind",t.text}},{"kind"});
    edit("patch",{{"node",t.integer},{"fields",object}},{"node","fields"});
    edit("connect",{{"from",t.integer},{"to",t.integer},{"pin",t.text}},{"from","to","pin"});
    edit("disconnect",{{"to",t.integer},{"pin",t.text}},{"to","pin"});
    edit("arrange",{{"positions",{{"type","object"},{"additionalProperties",point}}}},{"positions","revision"});
    const Json indices{{"type","array"},{"minItems",1},{"maxItems",128},{"items",t.integer}};
    edit("disconnect-many",{{"edges",indices}},{"edges","revision"});
}

class Plugin final : public IEditorPlugin {
public:
    void install(EditorPluginContext& c) override {
        if (!c.config.empty()) throw std::invalid_argument("material-graph 使用工程资源，无额外插件设置。");
        c.documents.add<GraphDocument>([this](EditorContext&,EditService&) {
            return std::make_shared<GraphDocument>(workspace_);
        });
        registerCommands(c.commands,c.session);
        c.setWindowCategory("material-graph","Rendering");
        c.assets.add(AssetEditorDescriptor{"shader-graph","Shader Graph","mg.open",
            "Shader Graph","mg.create",{".azmatgraph"},{},{},"material-graph"});
        registerVolume(c.overlays,c.commands,c.session);
        cameras_.install(c.overlays,c.commands,c.session,textures_);
        c.views.observations.add("materialGraph",[this,&s=c.session] {
            auto result = current(s).describe();
            result["cameras"]=cameras_.status();
            return result;
        });
        c.views.endFrame.add("material-graph",[this,&s=c.session] {
            textures_.collect();
            workspace_.restore(s);
            current(s).tick(s);
        });
        c.panels.registerFactory({"panel.material-graph",1,{"editor.panel"},{}},[this,&s=c.session] {
            return std::make_unique<GraphPanel>(s,cameras_,textures_);
        });
    }
    void shutdown() noexcept override {
        if (ImGui::GetCurrentContext()) cameras_.release();
    }
private:
    ShaderWorkspace workspace_;
    PreviewTextures textures_;
    CameraPreview cameras_;
};
}

void registerPlugin(EditorPluginRegistry& registry) {
    registry.registerFactory({"material-graph",1,{"editor.panel","editor.document"},{}},
        []{return std::make_unique<Plugin>();});
}
}
