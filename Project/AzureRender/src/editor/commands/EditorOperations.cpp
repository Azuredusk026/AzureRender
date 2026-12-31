#include "editor/commands/EditorOperationGroups.hpp"
#include "editor/commands/EditRegistry.hpp"
#include "editor/animation/AnimationOperations.hpp"
#include "editor/workbench/WorkbenchPresetService.hpp"
#include "editor/workbench/RenderTelemetry.hpp"
#include "editor/scene/SceneImportService.hpp"
#include "editor/EditorSession.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "runtime/camera/GameCameraService.hpp"
#include "runtime/ProjectReferenceViews.hpp"
#include "ecs/ReferenceCameraComponents.hpp"
#include "render/CameraProjection.hpp"
#include "scene/SceneDescription.hpp"
#include "runtime/ProjectSettings.hpp"
#include "editor/preview/ThumbnailProviderRegistry.hpp"
#include "editor/viewport/EditorCameraService.hpp"
#include <algorithm>
#include <fstream>
namespace azurerender {
EditRegistry editorOperations(EditorSession& session) {
    using Json=nlohmann::json;
    EditRegistry registry;
    registerAnimationOperations(registry,session);
    registerWorkbenchPresetOperations(registry,session);
    registerGraphOperations(registry,session);
    registerSceneImportOperations(registry,session);
    registerPrefabAuthoringOperations(registry,session);
    using editor_commands::schema;
    const editor_commands::ParameterTypes types;
    const auto& [text, boolean, integer, number, vector] = types;
    const editor_commands::DocumentOperations document(registry);
    editor_commands::registerSceneEdits(registry, session, types);
    editor_commands::registerContentEdits(registry, session, types);

    registry.add({"project.templates",1,schema(),false,false,false},[](EditorContext&,const Json&)->Json {return ProjectOpenService::templates();});
    registry.add({"document.describe",1,schema(),false,false,false},[&session](EditorContext& c,const Json&)->Json{return session.documents().describe(c.documentId());});
    registry.add({"document.save",1,schema({{"id",text}}),true,false,true},[&session](EditorContext& c,const Json& a)->Json {
        if (a.contains("id")) session.documents().save(a.at("id"));
        else c.save();
        return nullptr;
    });
    registry.add({"document.dirty",1,schema()},[&session](EditorContext&,const Json&) {
        return session.documents().dirtyReport();
    });
    registry.add({"document.save-all",1,schema(),true,false,true},[&session](EditorContext&,const Json&) {
        auto report=session.documents().dirtyReport();
        session.documents().saveAll();
        return Json{{"saved",report.at("count")}};
    });
    registry.add({"document.open",1,schema({{"path",text}},{"path"}),false,false,true},[&session](EditorContext&,const Json& a)->Json{return {{"id",session.openDocument(a.at("path"))},{"pending",true}};});
    registry.add({"document.activate",1,schema({{"id",text}},{"id"}),false,false,true},[&session](EditorContext&,const Json& a)->Json{session.requestDocumentActivation(a.at("id"));return {{"pending",true}};});
    registry.add({"project.recent",1,schema(),false,false,false},[&session](EditorContext&,const Json&)->Json {return session.projects().recent();});
    registry.add({"project.open",1,schema({{"path",text}},{"path"}),false,false,true},[&session](EditorContext&,const Json& a)->Json {
        auto candidate=session.projects().open(std::filesystem::u8path(a.at("path").get<std::string>()));
        const auto id=candidate->project().id;session.requestProject(std::move(candidate));return {{"project",id},{"pending",true}};
    });
    registry.add({"project.create",1,schema({{"templateId",text},{"destination",text},{"path",text},{"name",text}}),false,false,true},[&session](EditorContext&,const Json& a)->Json {
        if(session.context().importing()||session.documentGuard().state()==DocumentActionState::AwaitingDecision)throw EditRejection("Finish the current task first");
        if(!a.contains("templateId")) {
            auto candidate=session.projects().create("game",std::filesystem::u8path(a.at("path").get<std::string>()),a.at("name").get<std::string>());
            return {{"path",candidate->project().file.u8string()},{"pending",false}};
        }
        const auto destination=std::filesystem::u8path(a.at("destination").get<std::string>());
        return {{"task",session.startProjectCreation(a.at("templateId").get<std::string>(),destination,a.value("name",destination.filename().u8string()))}};
    });
    const SessionHistoryPolicy windowHistory{false, false, {}, true};
    const auto layoutCheckpoint = [&session] {
        return [&session, saved = session.workspace_] {
            session.workspace_ = saved;
            session.workspaceChanged_ = true;
        };
    };
    registry.add({"workspace.describe", 1, schema(), false, false, false},
        [&session](EditorContext&, const Json&) { return session.workspace_.snapshot(); });
    registry.addSession({"workspace.preset", 1, schema({{"id",text}}, {"id"}), false, false, false},
        [&session](EditorContext&, const Json& a) -> Json {
            const auto id = a.at("id").get<std::string>();
            try { session.workspace_.preset(id); }
            catch (const std::invalid_argument& e) { throw EditRejection(e.what()); }
            session.workspaceChanged_ = true;
            return {{"id",id}};
        }, layoutCheckpoint, windowHistory);
    registry.addSession({"workspace.reset", 1, schema(), false, false, false},
        [&session](EditorContext&, const Json&) -> Json {
            if (!session.executeInternal(EditorCommand::ResetLayout)) throw EditRejection("Cannot reset workspace");
            return nullptr;
        }, layoutCheckpoint, windowHistory);
    registry.addSession({"workspace.panel", 1, schema({{"id",text},{"visible",boolean}}, {"id","visible"}), false, false, false},
        [&session](EditorContext&, const Json& a) -> Json {
            session.workspace_.setVisible(a.at("id"), a.at("visible"));
            return a;
        }, [&session](const Json& a) {
            const auto id = a.at("id").get<std::string>();
            try {
                return [&session, id, visible = session.workspace_.visible(id)] {
                    session.workspace_.setVisible(id, visible);
                };
            } catch (const std::invalid_argument& e) { throw EditRejection(e.what()); }
        }, windowHistory);
    registry.add({"preview.types",1,schema(),false,false,false},[](EditorContext&,const Json&)->Json{return ThumbnailProviderRegistry::builtins().types();});
    for(const auto* operation:{"material.types","material.create","material.describe","material.field","material.graph","material.undo","material.redo","material.save"}){
        registry.add({operation,1,schema({{"type",text},{"mode",{{"type","string"},{"enum",{"replace","parameters"}}}},{"destination",text},{"asset",text},{"field",text},{"value",Json::object()},{"graph",{{"type","object"},{"additionalProperties",true}}}}),false,false,std::string(operation)!="material.types"&&std::string(operation)!="material.describe"},[&session,operation](EditorContext& context,const Json& args)->Json {
            if(std::string(operation)=="material.types")return MaterialTypeRegistry::builtins().describe();
            session.contentDirectories().cancelRefresh();
            const auto result=session.materials().execute(context,session.content(),operation,args);
            if(std::string(operation)!="material.describe"){session.assetReloadRequested_=true;session.contentDirectories().reset();}
            return result;
        });
    }
    registry.add({"material.slots",1,schema({{"node",text}},{"node"}),false,false,false},[](EditorContext& context,const Json& args)->Json{return MaterialEditingService::slots(context,args.at("node").get<std::string>());});
    document("material.assign",schema({{"nodes",{{"type","array"},{"items",text}}},{"slotId",text},{"material",text}},{"nodes","slotId","material"}),[&session](auto& context,const auto& args){MaterialEditingService::assign(context,args.at("nodes").template get<std::vector<std::string>>(),args.at("slotId").template get<std::string>(),args.at("material").template get<std::string>());session.assetReloadRequested_=true;});
    document("material.reset-slot",schema({{"nodes",{{"type","array"},{"items",text}}},{"slotId",text}},{"nodes","slotId"}),[&session](auto& context,const auto& args){MaterialEditingService::assign(context,args.at("nodes").template get<std::vector<std::string>>(),args.at("slotId").template get<std::string>(),{});session.assetReloadRequested_=true;});
    registry.add({"reference.reveal",1,schema({{"kind",text},{"id",text}},{"kind","id"}),false,false,false},[&session](EditorContext& c,const Json& a)->Json {
        const auto kind=a.at("kind").get<std::string>(),id=a.at("id").get<std::string>();
        if(kind=="node")session.selection().revealInHierarchy(id);
        else if(kind=="asset"){if(!c.isProject())throw EditRejection("Asset reveal requires a project");c.assets().resolveReference(id);session.assetReveal_=id;}
        else throw EditRejection("Unknown reference kind");return nullptr;
    });
    const auto settingSource=[](const Json& a) {
        const auto source=a.value("source",std::string("console"));
        if(source=="console")return SettingSource::Console;
        if(source=="user-file")return SettingSource::UserFile;
        if(source=="project")return SettingSource::Project;
        throw EditRejection("Unsupported settings write source");
    };
    registry.add({"settings.set",1,schema({{"name",text},{"value",Json::object()},{"source",text},{"onRestart",boolean}},{"name","value"}),false,false,false},
        [&session,settingSource](EditorContext&,const Json& a)->Json {
            const auto name=a.at("name").get<std::string>();
            if(settingSource(a)==SettingSource::Project&&(!session.context().isProject()||!projectSetting(name)))throw EditRejection("Setting belongs to editor preferences");
            if(name.rfind("editor.shortcuts.",0)==0){const auto value=a.at("value").get<std::string>();
                if(value.size()!=1||value[0]<'A'||value[0]>'Z')throw EditRejection("Scene shortcuts require one uppercase letter");
                const auto descriptions=session.settings().describe();
                for(const auto& entry:descriptions.items())if(entry.key().rfind("editor.shortcuts.",0)==0 && entry.key()!=name && entry.value().at("value")==value)throw EditRejection("Scene shortcut is already assigned");
            }
            const bool restart = a.value("onRestart", false);
            if (restart && settingSource(a) != SettingSource::Project)
                throw EditRejection("Startup presets require a project source");
            const auto result = restart ? session.settings().stageProjectRestart(name, std::make_optional(a.at("value")))
                                        : session.settings().set(name, a.at("value"), settingSource(a));
            if(!result.passed)throw EditRejection(result.diagnostic);
            if(name.rfind("render.features.",0)==0){session.settings().applyPending();session.assetReloadRequested_=true;}
            return {{"queued",true}};
        });
    registry.add({"settings.reset",1,schema({{"name",text},{"source",text},{"onRestart",boolean}},{"name"}),false,false,false},
        [&session,settingSource](EditorContext&,const Json& a)->Json {
            const auto name = a.at("name").get<std::string>();
            const bool restart = a.value("onRestart", false);
            if (settingSource(a) == SettingSource::Project && (!session.context().isProject() || !projectSetting(name)))
                throw EditRejection("Setting belongs to editor preferences");
            if (restart && settingSource(a) != SettingSource::Project)
                throw EditRejection("Startup presets require a project source");
            const auto result = restart ? session.settings().stageProjectRestart(name, std::nullopt)
                                        : session.settings().reset(name, settingSource(a));
            if(!result.passed)throw EditRejection(result.diagnostic);
            if(a.at("name").get<std::string>().rfind("render.features.",0)==0){session.settings().applyPending();session.assetReloadRequested_=true;}
            return {{"queued",true}};
        });
    registry.add({"settings.describe",1,schema({{"search",text}}),false,false,false},
        [&session](EditorContext&,const Json& a)->Json{return session.settings().describe(a.value("search",std::string()));});
    registry.add({"settings.project-save",1,schema(),false,false,true},[&session](EditorContext& c,const Json&)->Json{
        if(!c.isProject())throw EditRejection("Project settings require a project");session.settings().applyPending();
        const auto path=projectSettingsPath(c.project());session.settings().saveLayer(path,SettingSource::Project);return {{"path",path.u8string()}};
    });
    for(const auto& item:std::vector<std::pair<std::string,EditorCommand>>{
            {"document.reload",EditorCommand::Reload},
            {"history.undo",EditorCommand::Undo},{"history.redo",EditorCommand::Redo},
            {"preview.play",EditorCommand::Play},{"preview.simulate",EditorCommand::Simulate},{"preview.pause",EditorCommand::Pause},{"preview.resume",EditorCommand::Resume},
            {"preview.step",EditorCommand::Step},{"preview.stop",EditorCommand::Stop},
            {"assets.reload",EditorCommand::ReloadAssets},{"viewport.capture",EditorCommand::Capture}}) {
        const bool idle=item.second==EditorCommand::Save||item.second==EditorCommand::Reload||item.second==EditorCommand::Undo||item.second==EditorCommand::Redo;
        registry.add({item.first,1,schema(),idle,false,idle},[&session,command=item.second](EditorContext&,const Json&)->Json {
            if(!session.executeInternal(command))throw EditRejection(session.lastError_.empty()?"Operation unavailable":session.lastError_);
            return nullptr;
        });
    }
    registry.add({"history.end-edit",1,schema(),false,false,false},[&session](EditorContext&,const Json&)->Json{session.edits().endContinuousEdit();return nullptr;});
    registry.add({"history.cancel-edit",1,schema(),true,false,true},[&session](EditorContext&,const Json&)->Json{session.edits().cancelContinuousEdit();return nullptr;});
    registry.add({"project.build",1,schema({{"install",text},{"output",text},{"replace",boolean},
                  {"archive",boolean},{"testLaunch",boolean},{"filterExamples",boolean},
                  {"keepExamples",{{"type","array"},{"items",text},{"maxItems",256}}}},{"install","output"}),true,false,true},
        [&session](EditorContext&,const Json& a)->Json {
            session.startBuildInternal(std::filesystem::u8path(a.at("install").get<std::string>()),
                                       std::filesystem::u8path(a.at("output").get<std::string>()),
                                       {a.value("replace",false), a.value("archive",false), a.value("testLaunch",false),
                                        a.value("filterExamples",false), a.value("keepExamples",std::vector<std::string>{})});
            return nullptr;
        });
    registry.add({"project.build.cancel",1,schema(),false,false,false},
        [&session](EditorContext&,const Json&)->Json {
            if (!session.build_ || !session.build_->cancel()) throw EditRejection("This stage cannot be cancelled");
            return nullptr;
        });
    registry.add({"project.build.stop",1,schema(),false,false,false},
        [&session](EditorContext&,const Json&)->Json {
            if (!session.build_ || !session.build_->closeGame()) throw EditRejection("No exported game is running");
            return nullptr;
        });
    for (const auto& item : {std::pair{"project.build.verify", GameBuildAction::Verify},
                             std::pair{"project.build.play", GameBuildAction::Play}}) {
        registry.add({item.first,1,schema(),false,false,true},
            [&session,action=item.second](EditorContext&,const Json&)->Json {
                session.startBuildInternal({}, {}, {}, action);
                return nullptr;
            });
    }
    registry.add({"asset.import",1,schema({{"path",text}},{"path"}),true,false,true},[](EditorContext& c,const Json& a)->Json { return c.importAsset(std::filesystem::u8path(a.at("path").get<std::string>())); });
    registry.add({"asset.generate",1,schema({{"generator",text},{"output",text},{"parameters",Json::object()},
        {"inputs",{{"type","array"},{"maxItems",1024},{"items",text}}},{"dependencies",{{"type","array"},{"maxItems",1024},{"items",text}}},{"license",text},{"replace",boolean}},
        {"generator","output","parameters","license"}),true,false,true},[&session](EditorContext& c,const Json& a)->Json {
            if(!c.isProject())throw EditRejection("Asset generation requires a project session");
            session.contentDirectories().cancelRefresh();
            const auto output=a.at("output").get<std::string>();const auto extension=std::filesystem::path(output).extension();
            if(!a.value("replace",true)&&std::filesystem::exists(c.project().resolve(output)))throw EditRejection("Asset already exists; choose a new output name");
            if(extension!=".azurelevel"&&extension!=".azureprefab"&&extension!=".json"&&extension!=".gltf"&&extension!=".glb")throw EditRejection("Generated content requires a registered engine format");
            const auto validator=[extension](const std::string& source) {
                if(extension!=".glb") { const auto data=Json::parse(source);if(!data.is_object())throw EditRejection("Generated text requires an object"); }
            };
            const auto id=c.assets().generateAsset(session.generators(),a.at("generator").get<std::string>(),output,a.at("parameters"),
                a.value("inputs",std::vector<std::string>{}),a.value("dependencies",std::vector<std::string>{}),a.at("license").get<std::string>(),validator);
            c.notifyAssetVersionChanged();session.assetReloadRequested_=true;c.log("Generated asset: "+output);return id;
        });
    registry.add({"asset.import-start",1,schema({{"path",text}},{"path"}),false,false,true},[&session](EditorContext&,const Json& a)->Json { session.startImportTask(std::filesystem::u8path(a.at("path").get<std::string>()));return nullptr; });
    registry.add({"asset.import-drop",1,schema({{"path",text},{"place",boolean},{"parent",text},{"position",vector}},{"path"}),false,false,true},[&session](EditorContext&,const Json& a)->Json{return session.startDropImport(a);});
    registry.add({"asset.import-cancel",1,schema(),false,false,false},[&session](EditorContext&,const Json&)->Json { session.cancelImportTask();return nullptr; });
    registry.add({"asset.import-poll",1,schema(),true,false,true},[](EditorContext& c,const Json&)->Json { const auto value=c.pollImport();return value?Json(*value):Json(nullptr); });
    registry.add({"tasks.cancel",1,schema({{"id",text}},{"id"}),false,false,false},[&session](EditorContext&,const Json& a)->Json{session.tasks_->cancel(a.at("id").get<std::string>());return nullptr;});
    registry.add({"tasks.describe",1,schema(),false,false,false},[&session](EditorContext&,const Json&)->Json{return session.tasks().report();});
    registry.add({"feedback.describe",1,schema(),false,false,false},[&session](EditorContext&,const Json&)->Json{return session.feedback_.report();});
    registry.add({"feedback.dismiss",1,schema({{"id",text}}),false,false,false},[&session](EditorContext&,const Json& a)->Json{session.feedback_.dismiss(a.value("id",std::string()));session.lastError_.clear();return nullptr;});
    registry.add({"animation.preview",1,schema({{"state",text},{"time",number},{"previous",text},{"crossfade",number}},{"state"}),false,false,true},
        [](EditorContext& c,const Json& a)->Json { c.previewAnimation(a.at("state").get<std::string>(),a.value("time",0.0),a.value("previous",std::string()),a.value("crossfade",0.0));return nullptr; });
    registry.add({"animation.clear-preview",1,schema(),false,false,true},[](EditorContext& c,const Json&)->Json { c.clearAnimationPreview();return nullptr; });
    registry.add({"viewport.gizmo-mode",1,schema({{"value",integer}},{"value"}),false,false,true},
        [](EditorContext& c,const Json& a)->Json {
            const auto mode=a.at("value").get<unsigned>();if(mode>3)throw EditRejection("Unknown gizmo mode");
            c.setGizmoMode(static_cast<EditorContext::GizmoMode>(mode));return nullptr;
        });
    registry.add({"viewport.frame-selection",1,schema(),false,false,true},[&session](EditorContext& c,const Json&)->Json {
        if(c.selectedNodes().empty())throw EditRejection("Select an object to frame");
        session.frameSelectionRequested_=true;return nullptr;
    });
    registry.add({"viewport.describe",1,schema(),false,false,false},[&session](EditorContext&,const Json&)->Json {
        const auto& view=session.viewportView_;return {{"projection",view.projection==CameraProjectionKind::Orthographic?"orthographic":"perspective"},{"position",view.position},{"target",view.target},{"up",view.up},{"fov",view.fov},{"orthoHeight",view.orthoHeight},{"near",view.nearPlane},{"far",view.farPlane},{"projectionOffsetX",view.projectionOffsetX},{"projectionOffsetY",view.projectionOffsetY}};
    });
    const auto diagnosticCheckpoint = [&session] {
        return [&session, saved = session.viewportDiagnosticMode_, modes = session.viewportDiagnosticModes_] {
            session.viewportDiagnosticMode_ = modes == session.viewportDiagnosticModes_ ? saved : std::nullopt;
        };
    };
    const auto diagnostic = [&session](std::optional<unsigned> mode) -> Json {
        if (mode && *mode >= session.viewportDiagnosticModes_.size())
            throw EditRejection("Diagnostic mode unavailable in the active renderer");
        session.viewportDiagnosticMode_ = mode;
        return mode ? Json(*mode) : Json(nullptr);
    };
    const Json diagnosticId = {{"type","integer"},{"minimum",-1},{"maximum",UINT32_MAX}};
    registry.addSession({"viewport.diagnostic-mode",1,schema({{"value",diagnosticId}},{"value"}),false,false,true},
        [diagnostic](EditorContext&,const Json& a)->Json {
            if (a.at("value") == -1) return diagnostic(std::nullopt);
            return diagnostic(a.at("value").get<unsigned>());
        }, diagnosticCheckpoint, windowHistory);
    const Json resourceId = {{"type","integer"},{"minimum",0},{"maximum",UINT32_MAX}};
    registry.addSession({"graph.preview",1,schema({{"resource",resourceId}},{"resource"}),false,false,true},
        [&session,diagnostic](EditorContext&,const Json& a)->Json {
            const auto mode = session.renderTelemetry().diagnostic(a.at("resource").get<unsigned>());
            if (!mode) throw EditRejection("No viewport diagnostic is registered for this resource");
            return diagnostic(mode);
        }, diagnosticCheckpoint, windowHistory);
    registry.addSession({"viewport.diagnostic-cycle",1,schema(),false,false,true},[&session,diagnostic](EditorContext& c,const Json&)->Json{
        const auto modes=session.viewportDiagnosticModes_.size();
        if(modes>1){
            const auto current=session.viewportDiagnosticMode_.value_or(c.renderSettings().diagnosticView);
            return diagnostic(static_cast<unsigned>((current+1)%modes));
        }
        return nullptr;
    }, diagnosticCheckpoint, windowHistory);
    registry.add({"viewport.overlays",1,schema(),false,false,false},[&session](EditorContext&,const Json&)->Json{return session.viewportOverlays().describe();});
    registry.addSession({"viewport.overlay-policy",1,schema({{"category",text},{"policy",text}},{"category","policy"}),false,false,true},[&session](EditorContext&,const Json& a)->Json{
        const auto category=a.at("category").get<std::string>(),policy=a.at("policy").get<std::string>();
        if(!session.viewportOverlays().contains(category)||(policy!="hidden"&&policy!="selected"&&policy!="all"))throw EditRejection("Invalid viewport helper category or visibility policy");
        session.viewportOverlayPolicies()[category]=policy;return nullptr;
    }, [&session] {
        return [&session, saved = session.viewportOverlayPolicies()] { session.viewportOverlayPolicies() = saved; };
    }, windowHistory);
    registry.add({"viewport.camera-preview",1,schema({{"node",text}},{"node"}),false,false,true},[&session](EditorContext& c,const Json& a)->Json{
        const auto node=a.at("node").get<std::string>();const auto data=c.componentData(node,"azure.camera");
        if(data.is_null())throw EditRejection("Selected object has no GameCamera");
        const auto& metadata=runtimeComponentRegistry().metadata();
        game::GameCamera camera;metadata.decode("azure.camera",&camera,{{"type","azure.camera"},{"version",metadata.type("azure.camera").version},{"data",data}});
        const auto scene=c.scene().renderDescription();const auto matrices=scene::resolveNodeWorldTransforms(scene);
        for(std::size_t i=0;i<scene.nodes.size();++i)if(scene.nodes[i].id==node){
            auto view=gameCameraView(camera,matrices[i]);
            const auto data=c.componentData(node,"azure.reference-camera");
            if(!data.is_null()){
                game::ReferenceCamera reference;metadata.decode("azure.reference-camera",&reference,{{"type","azure.reference-camera"},{"version",metadata.type("azure.reference-camera").version},{"data",data}});
                if(reference.enabled){const auto views=loadProjectReferenceViews(c.project());const auto found=views.views.find(reference.view);if(found==views.views.end())throw EditRejection("Reference camera view is not installed: "+reference.view);
                    view.referenceCalibration=ReferenceCameraCalibration{found->second,{reference.anchorPosition,reference.anchorRight,reference.anchorUp,reference.anchorBack},1};validateCameraView(view,1);}
            }
            static_cast<CameraViewDescriptor&>(session.viewportView_)=view;session.viewportViewChanged_=true;return nullptr;
        }
        throw EditRejection("Camera owner no longer exists");
    });
    registry.add({"viewport.orientation",1,schema({{"axis",text}},{"axis"}),false,false,true},[&session](EditorContext&,const Json& a)->Json{
        auto candidate=session.viewportView_;EditorCameraService::orient(candidate,a.at("axis").get<std::string>());session.viewportView_=candidate;session.viewportViewChanged_=true;return nullptr;
    });
    registry.add({"viewport.projection",1,schema({{"value",text}},{"value"}),false,false,true},[&session](EditorContext&,const Json& a)->Json{
        const auto kind=a.at("value").get<std::string>();if(kind!="perspective"&&kind!="orthographic")throw EditRejection("Unknown viewport projection");
        auto candidate=session.viewportView_;EditorCameraService::projection(candidate,kind=="perspective"?CameraProjectionKind::Perspective:CameraProjectionKind::Orthographic);session.viewportView_=candidate;session.viewportViewChanged_=true;return nullptr;
    });
    registry.add({"viewport.fly-speed",1,schema({{"steps",number}},{"steps"}),false,false,true},[&session](EditorContext&,const Json& a)->Json{
        const auto steps=a.at("steps").get<double>();if(!std::isfinite(steps)||std::abs(steps)>100)throw EditRejection("Flight wheel steps must be finite and within 100");
        const auto value=std::clamp(session.settings().get("editor.camera.flySpeed").get<double>()*std::exp(steps*.16),.01,10000.);
        const auto result=session.settings().set("editor.camera.flySpeed",value,SettingSource::UserFile);if(!result.passed)throw EditRejection(result.diagnostic);session.settings().applyPending();return value;
    });
    registry.add({"document.close",1,schema({{"id",text},{"decision",text}}),false,false,false},[&session](EditorContext&,const Json& a)->Json {
        if(a.contains("id")){if(session.playing()||session.building())throw EditRejection("Document close requires edit mode");session.requestDocumentClose(a.at("id"),a.value("decision",std::string("ask")));return {{"pending",true}};}
        if(!session.requestWindowClose())throw EditRejection(session.lastError_);return nullptr;
    });
    registry.add({"document.decision",1,schema({{"value",text}},{"value"}),false,false,false},[&session](EditorContext&,const Json& a)->Json {
        const auto decision=a.at("value").get<std::string>();
        if(decision!="save"&&decision!="discard"&&decision!="cancel")throw EditRejection("Unknown document decision");
        if(!session.resolveDocumentAction(decision=="save"?DocumentDecision::Save:decision=="discard"?DocumentDecision::Discard:DocumentDecision::Cancel))throw EditRejection(session.lastError_);return nullptr;
    });
    registry.add({"viewport.debug-overlay",1,schema({{"enabled",boolean}},{"enabled"}),false,false,false},
        [&session](EditorContext&,const Json& a)->Json { session.debugOverlay=a.at("enabled").get<bool>();return nullptr; });
    registry.add({"preview.level",1,schema({{"value",text}},{"value"}),false,false,false},
        [&session](EditorContext&,const Json& a)->Json {
            if(!session.levels())throw EditRejection("Level requires Play");
            session.levels()->request(a.at("value").get<std::string>());return nullptr;
        });
    registry.add({"script.write",1,schema({{"path",text},{"value",{{"type","string"},{"maxLength",2097152}}}},{"path","value"}),false,false,false},
        [&session](EditorContext& c,const Json& a)->Json {
            if(session.building())throw EditRejection("Script writes require a finished build");
            const auto reference=a.at("path").get<std::string>();
            if(reference.rfind("engine:/",0)==0)throw EditRejection("Script writes require a project mount");
            const auto path=c.project().resolve(reference);
            if(path.extension()!=".lua")throw EditRejection("Script write expects a Lua asset");
            const auto source=a.at("value").get<std::string>();
            if(source.size()>2097152)throw EditRejection("Script exceeds source budget");
            std::ofstream output(path);output<<source;output.close();
            if(!output)throw std::runtime_error("Cannot save script");
            if(session.scripts())session.scripts()->reloadChanged();return nullptr;
        });
    registerProposalOperations(registry,session);
    registerScriptAuthoringOperations(registry,session);
    registerDiagnosticOperations(registry,session);
    registerDeveloperOperations(registry,session);
    return registry;
}
}
