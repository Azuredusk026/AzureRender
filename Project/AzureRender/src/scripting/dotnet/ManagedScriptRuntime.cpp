#include "scripting/dotnet/ManagedScriptRuntime.hpp"
#include "scripting/dotnet/ManagedModule.hpp"
#include "scripting/ScriptHostSession.hpp"
#include "scripting/ScriptDatasets.hpp"
#include "scripting/GeneratedBindings.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include <chrono>
#include <cmath>
#include <fstream>
#include <map>
#include <stdexcept>
namespace azurerender {
namespace {
using Json=nlohmann::json;
std::string read(const std::filesystem::path& path,std::size_t limit) {
    if(std::filesystem::file_size(path)>limit)throw std::length_error("Managed script content exceeds byte budget");
    std::ifstream input(path,std::ios::binary);if(!input)throw std::runtime_error("Cannot read managed script content");
    return {std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>()};
}
void configuration(const Json& config) {
    const auto backend=config.at("backend").get<std::string>();
    if(backend!="coreclr" && backend!="nativeaot")throw std::invalid_argument("Unknown managed backend");
    for(const auto& field:config.items())if(field.key()!="schemaVersion" && field.key()!="backend" && field.key()!="module"
        && !(backend=="coreclr" && field.key()=="runtimeConfig"))throw std::invalid_argument("Unknown managed configuration field");
    for(const auto* field:{"module","runtimeConfig"}) {
        if(backend=="nativeaot" && std::string(field)=="runtimeConfig")continue;
        if(!config.at(field).is_string() || config.at(field).get<std::string>().empty())throw std::invalid_argument("Managed module requires a resource reference");
    }
}
}
struct ManagedScriptRuntime::Impl {
    RuntimeLifecycle& runtime;
    AssetDatabase& assets;
    std::string backend;
    std::shared_ptr<ScriptBindingHost> host;
    ScriptHostSession session;
    ManagedModule module;
    ScriptDatasets datasets{assets};
    struct Entry {
        ScriptObject object;
        std::string asset,librarySet,attempted;
        bool active=false;
        std::shared_ptr<const ScriptDatasets::Sources> attemptedData,acceptedData;
    };
    bool synchronized=false;
    std::map<ecs::Entity,Entry> entries;
    std::vector<std::string> errors;
    std::vector<StructuredDiagnostic> diagnostics;
    mutable std::vector<StructuredDiagnostic> visibleDiagnostics;
    std::shared_ptr<ManagedBuildCoordinator> builder;
    bool playback = false;
    std::uint64_t diagnosticSequence=0;
    bool closed=false;
    std::uint64_t revision=0;
    std::chrono::steady_clock::time_point nextPoll{};
    Impl(RuntimeLifecycle& r,GameRuntime& g,AssetDatabase& a,const Json& config)
        :runtime(r),assets(a),backend(config.at("backend").get<std::string>()),host(std::make_shared<ScriptBindingHost>(r,g)),session(host),
         module(backend,a.resolveReference(config.at("module").get<std::string>()),
             backend=="coreclr"?a.resolveReference(config.at("runtimeConfig").get<std::string>()):std::filesystem::path()) {
        const auto handshake=module.call(session.api(),{{"operation","handshake"},{"apiVersion",kScriptBindingVersion}});
        if(handshake.at("bindingHash")!=kScriptBindingHash)throw std::runtime_error("Managed module binding description is stale");
        for(const auto& asset:assets.records())if(asset.second.path.extension()==".azscript")
            static_cast<void>(source(asset.second.virtualPath));
    }
    void open() const {if(closed)throw std::logic_error("Managed script runtime is closed");}
    void error(const std::string& text,const std::string& node={},const std::string& asset={}) {
        if(errors.empty() || errors.back()!=text){if(errors.size()==128)errors.erase(errors.begin());errors.push_back(text);RuntimeDiagnostics::instance().warning("script",text);
            StructuredDiagnostic diagnostic;diagnostic.id="managed-"+std::to_string(++diagnosticSequence);diagnostic.source="script."+backend;diagnostic.code="ScriptFailed";
            diagnostic.message=text;diagnostic.node=node;diagnostic.asset=asset;
            if(!asset.empty())try{diagnostic.path=assets.resolveReference(asset).u8string();}catch(...){}
            if(diagnostics.size()==128)diagnostics.erase(diagnostics.begin());diagnostics.push_back(std::move(diagnostic));
        }
    }
    Json command(const Json& request){return module.call(session.api(),request);}
    struct Source {Json manifest;std::string fingerprint;std::filesystem::path assembly;};
    Source source(const std::string& reference) {
        const auto path=assets.resolveReference(reference);
        if(path.extension()!=".azscript")throw std::invalid_argument("Managed script requires a versioned .azscript manifest");
        const auto bytes=read(path,kScriptInteropByteLimit);auto manifest=Json::parse(bytes);
        if(!manifest.is_object() || !manifest.at("schemaVersion").is_number_integer() || manifest.at("schemaVersion")!=1
            || !manifest.at("type").is_string() || manifest.at("type").get<std::string>().empty())throw std::invalid_argument("Invalid managed script manifest");
        for(const auto& field:manifest.items())if(field.key()!="schemaVersion" && field.key()!="type" && field.key()!="assembly")throw std::invalid_argument("Unknown managed script manifest field");
        Source value{manifest,bytes,{}};
        if(backend=="coreclr") {
            value.assembly=assets.resolveReference(manifest.at("assembly").get<std::string>());
            value.fingerprint+=read(value.assembly,16*1024*1024);
        }
        return value;
    }
    void callback(Entry& entry,const std::string& name,Json parameters=Json::object()) {
        if(!entry.active)return;
        if(name=="update")host->beginUpdate(entry.object,[&entry]{
            return entry.acceptedData->values();
        });
        else host->beginCallback();
        try {
            parameters["operation"]="callback";parameters["id"]=entry.object.node;parameters["callback"]=name;
            command(parameters);host->endCallback(true);
        }catch(const std::exception& failure){host->endCallback(false);entry.active=false;error(entry.asset+": "+failure.what(),entry.object.node,entry.asset);}
    }
    void closeEntry(Entry& entry) {
        if(entry.active && host->valid(entry.object))callback(entry,"shutdown");
        command({{"operation","closeObject"},{"id",entry.object.node}});entry.active=false;
    }
    bool prepare(Entry& entry,const Source& content) {
        entry.attempted=content.fingerprint;host->beginCallback(true);bool callbackActive=true;
        try {
            command({{"operation","prepare"},{"id",entry.object.node},{"object",ScriptBindingHost::encode(entry.object)},
                {"assembly",content.assembly.u8string()},{"type",content.manifest.at("type")}});
            host->endCallback(true);callbackActive=false;
            host->commitInitialization([&]{if(entry.active)callback(entry,"shutdown");});
            command({{"operation","activate"},{"id",entry.object.node}});entry.active=true;return true;
        }catch(const std::exception& failure) {
            if(callbackActive)host->endCallback(false);else host->cancelInitialization();
            try{command({{"operation","cancel"},{"id",entry.object.node}});}catch(...){}
            error(entry.asset+": "+failure.what(),entry.object.node,entry.asset);return false;
        }
    }
    void refresh(Entry& entry,bool probe=false) {
        const auto code=source(entry.asset);
        auto tables=std::make_shared<const ScriptDatasets::Sources>(
            datasets.load(entry.librarySet,probe ? entry.attemptedData.get() : nullptr));
        if (!tables->libraries.empty())
            throw std::invalid_argument("Managed scripts accept data tables only");
        if (entry.attemptedData && entry.attempted==code.fingerprint && !(*entry.attemptedData!=*tables)) {
            if (entry.acceptedData==entry.attemptedData) entry.acceptedData=tables;
            entry.attemptedData=std::move(tables);
            return;
        }
        // Stage every table first. An invalid edit may not replace a live
        // program's data source, even when the assembly itself is unchanged.
        static_cast<void>(tables->values());
        entry.attemptedData=tables;
        if (prepare(entry,code)) entry.acceptedData=std::move(tables);
    }
    void synchronize() {
        open();
        synchronized=true;
        if(revision!=runtime.sceneRevision()) {
            for(auto& entry:entries)command({{"operation","closeObject"},{"id",entry.second.object.node}});
            entries.clear();revision=runtime.sceneRevision();
        }
        for(auto it=entries.begin();it!=entries.end();) {
            const auto* script=runtime.world().tryGet<game::Script>(it->first);
            if(!script || !script->enabled || script->asset!=it->second.asset ||
               script->librarySet!=it->second.librarySet || !host->valid(it->second.object)) {closeEntry(it->second);it=entries.erase(it);}else ++it;
        }
        runtime.world().each<game::Script>([&](auto entity,const auto& script) {
            if(!script.enabled || script.asset.empty() || entries.count(entity))return;
            auto inserted=entries.emplace(entity,Entry{host->object(runtime.nodeId(entity)),script.asset,script.librarySet});
            try{refresh(inserted.first->second);}catch(const std::exception& failure){error(script.asset+": "+failure.what(),runtime.nodeId(entity),script.asset);}
        });
    }
    void reload(bool probe=false) {
        synchronize();
        if(backend=="nativeaot"){error("NativeAOT reload requires a rebuilt module and a new process");return;}
        for(auto& entry:entries)try {
            refresh(entry.second,probe);
        }catch(const std::exception& failure){error(entry.second.asset+": "+failure.what(),entry.second.object.node,entry.second.asset);}
    }
    void shutdown() noexcept {
        if(closed)return;
        builder.reset();
        for(auto& entry:entries)try{closeEntry(entry.second);}catch(...){}
        entries.clear();try{command({{"operation","closeSession"}});}catch(...){}
        session.close();host->close();closed=true;
    }
};
ManagedScriptRuntime::ManagedScriptRuntime(RuntimeLifecycle& runtime,GameRuntime& game,AssetDatabase& assets,const Json& config) {
    configuration(config);impl_=std::make_unique<Impl>(runtime,game,assets,config);initialize();
    if (impl_->backend == "coreclr") {
        auto options = ManagedBuildOptions::development();
        if (options.enabled) {
            try { configureAutoBuild(std::move(options), {}); }
            catch (const std::exception& error) { impl_->error(error.what()); }
        }
    }
}
ManagedScriptRuntime::~ManagedScriptRuntime(){shutdown();}
void ManagedScriptRuntime::initialize(){impl_->open();}
bool ManagedScriptRuntime::setPreviewDataset(ScriptDatasetSnapshot data) {
    impl_->open();
    if (impl_->synchronized) throw std::logic_error("Install dataset previews before running scripts");
    impl_->datasets.installPreview(std::move(data));
    return true;
}
void ManagedScriptRuntime::fixedStep(double delta) {
    if(!std::isfinite(delta) || delta<0)throw std::invalid_argument("Script step requires finite nonnegative delta");
    if (impl_->builder) pollBuild();
    impl_->synchronize();const auto now=std::chrono::steady_clock::now();
    if(impl_->backend=="coreclr" && now>=impl_->nextPoll){impl_->nextPoll=now+std::chrono::milliseconds(500);impl_->reload(true);}
    for(auto& entry:impl_->entries)impl_->callback(entry.second,"update",{{"delta",delta}});
}
void ManagedScriptRuntime::dispatch(const PhysicsEvent& event) {
    impl_->open();for(auto entity:{event.trigger,event.other}) {
        const auto found=impl_->entries.find(entity);if(found!=impl_->entries.end())
            impl_->callback(found->second,"trigger",{{"other",impl_->runtime.nodeId(entity==event.trigger?event.other:event.trigger)},{"entered",event.entered}});
    }
}
void ManagedScriptRuntime::dispatchInteraction(const InteractionTarget& event) {
    impl_->open();if(event.revision!=impl_->runtime.sceneRevision() || impl_->runtime.entity(event.node)!=event.target
        || impl_->runtime.entity(event.actorNode)!=event.actor)return;
    const auto found=impl_->entries.find(event.target);if(found!=impl_->entries.end())impl_->callback(found->second,"interact",{{"actor",event.actorNode}});
}
void ManagedScriptRuntime::reloadChanged(){impl_->reload();}
void ManagedScriptRuntime::configureAutoBuild(ManagedBuildOptions options, ManagedBuildHost host) {
    impl_->open();
    if (impl_->backend != "coreclr") throw std::logic_error("NativeAOT requires an offline rebuild");
    host.access = [this, access = std::move(host.access)] {
        auto result = access ? access() : ManagedBuildAccess{};
        result.playing |= impl_->playback;
        result.readOnly |= impl_->closed;
        return result;
    };
    host.reload = [this, callback = std::move(host.reload)] {
        reloadChanged();
        if (callback) callback();
    };
    impl_->builder = std::make_shared<ManagedBuildCoordinator>(impl_->assets, std::move(options), std::move(host));
}
ManagedBuildCoordinator* ManagedScriptRuntime::autoBuild() noexcept { return impl_->builder.get(); }
bool ManagedScriptRuntime::pollBuild() {
    impl_->open();
    // A host callback can close its preview. Keep the current transaction
    // alive until the owner has returned from the callback.
    const auto current = impl_->builder;
    return current && current->poll();
}
void ManagedScriptRuntime::shutdown() noexcept{impl_->shutdown();}
void ManagedScriptRuntime::setLevelHandler(std::function<void(std::string)> handler){impl_->host->setLevelHandler(std::move(handler));}
void ManagedScriptRuntime::setLevelSession(LevelSession& levels){
    impl_->playback = true;
    impl_->host->setLevelSession(levels);
}
void ManagedScriptRuntime::setAudioHandler(std::function<void(ecs::Entity)> handler){impl_->host->setAudioHandler(std::move(handler));}
void ManagedScriptRuntime::setAudioTransport(PresentationRuntime& presentation){impl_->host->setAudioTransport(presentation);}
void ManagedScriptRuntime::setUiHandler(std::function<void(std::string,std::string)> handler){impl_->host->setUiHandler(std::move(handler));}
void ManagedScriptRuntime::setUiProvider(std::function<GameUi*()> provider){impl_->host->setUiProvider(std::move(provider));}
void ManagedScriptRuntime::setSaveStore(std::shared_ptr<ProjectSaveStore> store){impl_->host->setSaveStore(std::move(store));}
void ManagedScriptRuntime::setMediaService(std::shared_ptr<IMediaLibraryService> service){impl_->host->setMediaService(std::move(service));}
std::size_t ManagedScriptRuntime::activeCount() const {std::size_t count=0;for(const auto& entry:impl_->entries)if(entry.second.active)++count;return count;}
const std::vector<std::string>& ManagedScriptRuntime::errors() const{return impl_->errors;}
const std::vector<StructuredDiagnostic>& ManagedScriptRuntime::diagnostics() const {
    if (!impl_->builder || impl_->builder->problems().empty()) return impl_->diagnostics;
    const auto& issues = impl_->builder->problems();
    impl_->visibleDiagnostics = impl_->diagnostics;
    impl_->visibleDiagnostics.insert(impl_->visibleDiagnostics.end(), issues.begin(), issues.end());
    return impl_->visibleDiagnostics;
}
ScriptRuntimeCapabilities ManagedScriptRuntime::capabilities() const{return {impl_->backend,impl_->backend=="coreclr",true};}
}
