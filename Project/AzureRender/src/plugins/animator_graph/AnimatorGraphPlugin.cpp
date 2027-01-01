#include "AnimatorGraphPlugin.hpp"
#include "GraphDocument.hpp"
#include "editor/EditorSession.hpp"
#include "editor/commands/EditorOperationGroups.hpp"
#include "editor/plugins/EditorPluginContext.hpp"
#include <imgui.h>
#include "ui/NodeGraphCanvas.hpp"

namespace azurerender::animator_graph {
std::unique_ptr<IEditorPanel> makePanel(EditorSession&);

namespace {
GraphDocument& current(EditorSession& session) { return session.documentService<GraphDocument>(); }

void registerEdits(EditRegistry& registry, EditorSession& session) {
    using editor_commands::schema;
    const editor_commands::ParameterTypes type;
    const Json index{{"type","integer"},{"minimum",0},{"maximum",65535}};
    const Json object{{"type","object"},{"additionalProperties",true}};
    registry.add({"animator.describe",1,schema()},[&session](EditorContext&,const Json&) {
        return current(session).describe(true);
    });
    registry.add({"animator.create",1,schema({{"destination",type.text},{"node",type.text}},{"destination"}),
        true,false,true},[&session](EditorContext& context,const Json& args) {
            return GraphDocument::create(session,context,args.at("destination"),args.value("node",""));
        });
    registry.add({"animator.attach",1,schema({{"node",type.text},{"revision",type.integer}},{"node","revision"}),
        true,false,true},[&session](EditorContext&,const Json& args) {
            auto& doc=current(session);
            if (args.at("revision")!=doc.revision()) throw EditRejection("动画图已变化。");
            return doc.attach(session,args.at("node"));
        });
    registry.add({"animator.open",1,schema({{"node",type.text},{"asset",type.text},
        {"create",type.boolean},{"discard",type.boolean}}),false,false,true},
        [&session](EditorContext&,const Json& args) {
            auto& doc = current(session);
            doc.open(args);
            session.edits().discardSessionHistory("animator-graph");
            return doc.describe();
        });
    registry.add({"animator.save",1,schema({{"copy",type.text}}),false,false,true},[&session](EditorContext&,const Json& args) {
        auto& doc=current(session);
        const auto copy=args.value("copy","");
        const bool writing=doc.dirty() || !copy.empty();
        if (writing) session.contentDirectories().cancelRefresh();
        doc.save(copy);
        if (writing) session.contentDirectories().reset();
        session.edits().endContinuousEdit();
        return doc.describe();
    });
    registry.add({"animator.preview",1,schema({{"action",type.text},{"seconds",type.number}},{"action"}),
        false,false,true},[&session](EditorContext&,const Json& args) {
            current(session).playback(args);
            return current(session).describe();
        });
    registry.add({"animator.input",1,schema({{"values",object}},{"values"})},
        [&session](EditorContext&,const Json& args) {
            current(session).inputs(session,args.at("values"));
            return current(session).describe();
        });

    const Json axis{{"type","number"},{"minimum",-ui::NodeGraphCanvas::maxPan},{"maximum",ui::NodeGraphCanvas::maxPan}};
    for (const std::string action : {"arrange","disconnect","layer.add","layer.patch","layer.move","layer.remove",
         "state.add","state.patch","state.entry","state.remove","state.remove-many","transition.add","transition.patch",
         "transition.remove","timing.patch","parameter.add","parameter.patch","parameter.remove"}) {
        const bool add = action.find(".add") != std::string::npos;
        const bool patch = action.find(".patch") != std::string::npos;
        Json fields{{"revision",type.integer},{"layer",index}}, required = Json::array();
        if (action=="arrange") {
            const auto point=schema({{"node",index},{"x",axis},{"y",axis}},{"node","x","y"});
            fields["positions"]={{"type","array"},{"minItems",1},{"maxItems",65536},{"items",point}};
            required={"revision","positions"};
        } else if (action=="disconnect") {
            fields["edges"]={{"type","array"},{"minItems",1},{"maxItems",65535},{"items",index}};
            required={"revision","edges"};
        } else if (action=="state.remove-many") {
            fields["indices"]={{"type","array"},{"minItems",1},{"maxItems",65535},{"items",index}};
            required={"revision","indices"};
        } else if (!add && action != "layer.patch" && action != "layer.remove") {
            fields["index"] = index;
            required.push_back("index");
        }
        if (add || patch) { fields["fields"] = object; required.push_back("fields"); }
        if (action=="state.add")
            fields["position"]={{"type","array"},{"minItems",2},{"maxItems",2},{"items",axis}};
        if (action == "transition.add") fields["any"] = type.boolean;
        if (action == "timing.patch") fields["branch"] = type.boolean;
        registry.addSession({"animator."+action,1,schema(fields,required),false,false,true},
            [action,&session](EditorContext&,const Json& args) {
                auto& doc = current(session);
                try { doc.edit(action,args); }
                catch (const std::exception& error) { throw EditRejection(error.what()); }
                return doc.describe();
            },[&session] { return current(session).checkpoint(); },{false,patch,{},false,"animator-graph"});
    }
}

class Plugin final : public IEditorPlugin {
public:
    void shutdown() noexcept override {}
    void install(EditorPluginContext& c) override {
        c.setWindowCategory("animator-graph","Animation");
        c.assets.add(AssetEditorDescriptor{"animator-controller","Animator Controller","animator.open",
            "Animator Controller","animator.create",{".azureanim",".azureanim.json"},
            "azure.animator","Open in Animator","animator-graph"});
        c.documents.add<GraphDocument>([](EditorContext& context, EditService&) {
            return std::make_shared<GraphDocument>(context);
        });
        registerEdits(c.commands,c.session);
        c.views.observations.add("animatorGraph",[&s=c.session] { return current(s).describe(); });
        c.views.endFrame.add("animator-graph",[&s=c.session] {
            current(s).tick(s,ImGui::GetCurrentContext() ? ImGui::GetIO().DeltaTime : 0.);
        });
        c.panels.registerFactory({"panel.animator-graph",1,{"editor.panel"},{}},
            [&s=c.session] { return makePanel(s); });
    }
};
}
void registerPlugin(EditorPluginRegistry& registry) {
    registry.registerFactory({"animator_graph",1,{"editor.panel"},{}},[] {return std::make_unique<Plugin>();});
}
}
