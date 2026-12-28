#define SOL_ALL_SAFETIES_ON 1
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 5321)
#endif
#include <sol/sol.hpp>
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#include "runtime/ScriptRuntime.hpp"
#include "scripting/lua/ScriptWatchReader.hpp"
#include "runtime/LuaLibrarySet.hpp"
#include "runtime/LuaDataset.hpp"
#include "scripting/GeneratedBindings.hpp"
#include "scripting/ScriptBindingHost.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <regex>
#include <set>
#include <utility>
namespace azurerender {
namespace {
using Json=nlohmann::json;
constexpr std::size_t sourceBudget=1024*1024;
sol::object datasetValue(sol::state& lua,const Json& value) {
    if(value.is_number_integer())return sol::make_object(lua,value.get<lua_Integer>());
    if(value.is_number_float())return sol::make_object(lua,value.get<double>());
    if(value.is_boolean())return sol::make_object(lua,value.get<bool>());
    if(value.is_string())return sol::make_object(lua,value.get_ref<const std::string&>());
    const int count=static_cast<int>(value.size());
    auto result=lua.create_table(value.is_array()?count:0,value.is_object()?count:0);
    if(value.is_array()) {
        int index=1;
        for(const auto& child:value)result.set(index++,datasetValue(lua,child));
    } else {
        for(const auto& item:value.items())result.set(item.key(),datasetValue(lua,item.value()));
    }
    return sol::make_object(lua,result);
}

Json json(const sol::object& value,unsigned depth=0) {
    if(depth>16)throw std::invalid_argument("Lua value nesting exceeds limit");
    switch(value.get_type()) {
    case sol::type::boolean:return value.as<bool>();
    case sol::type::number: {
        const double number=value.as<double>();
        if(!std::isfinite(number))throw std::invalid_argument("Lua numeric property must be finite");
        if(std::floor(number)==number && number>=-2147483648.0 && number<=4294967295.0)
            return static_cast<std::int64_t>(number);
        return number;
    }
    case sol::type::string:return value.as<std::string>();
    case sol::type::table: {
        // A sol table iterator owns stack slots. A second traversal through
        // std::distance copies that owner and can pop the next Lua argument.
        // Validate raw keys while decoding each array in a single traversal.
        const sol::table table = value.as<sol::table>();
        const auto count = table.size();
        if (count > 1024) throw std::invalid_argument("Lua array exceeds limit");
        Json array = Json::array();
        array.get_ref<Json::array_t&>().resize(count);
        std::size_t seen = 0;
        for (const auto& entry : table) {
            if (entry.first.get_type() != sol::type::number)
                throw std::invalid_argument("Expected dense Lua array");
            const double key = entry.first.as<double>();
            if (!(key >= 1 && key <= static_cast<double>(count) && std::floor(key) == key))
                throw std::invalid_argument("Expected dense Lua array");
            array[static_cast<std::size_t>(key) - 1] = json(entry.second, depth + 1);
            ++seen;
        }
        if (seen != count) throw std::invalid_argument("Expected dense Lua array");
        return array;
    }
    default:throw std::invalid_argument("Unsupported reflected Lua value");
    }
}
sol::object luaValue(sol::state& lua,const Json& value) {
    if(value.is_boolean())return sol::make_object(lua,value.get<bool>());
    if(value.is_number())return sol::make_object(lua,value.get<double>());
    if(value.is_string())return sol::make_object(lua,value.get<std::string>());
    if(value.is_array()) {
        auto table=lua.create_table();unsigned index=1;
        for(const auto& entry:value)table[index++]=luaValue(lua,entry);
        return sol::make_object(lua,table);
    }
    return sol::make_object(lua,sol::nil);
}
void instructionLimit(lua_State* state,lua_Debug*) {luaL_error(state,"Script instruction budget exceeded");}
}
struct ScriptRuntime::Impl {
    RuntimeLifecycle& runtime;
    AssetDatabase& assets;
    ScriptBindingHost host;
    sol::state lua;
    sol::protected_function objectMetadataFactory;
    sol::table readOnlyFields;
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
    struct Program {
        std::string manifest;
        std::map<std::string,TableSource> tables;
        std::vector<Chunk> chunks;

        bool operator!=(const Program& other) const {
            return manifest!=other.manifest || tables!=other.tables || chunks!=other.chunks;
        }
    };
    struct Entry {
        ScriptObject object;
        std::string asset,librarySet;
        Program attemptedSource;
        sol::environment environment;
        bool active=true;
        int initializationBudget=100000;
    };
    std::map<ecs::Entity,Entry> entries;
    std::optional<TableSource> previewDataset;
    bool watchEnabled = false;
    bool synchronized = false;
    std::vector<std::string> errors;
    std::vector<StructuredDiagnostic> diagnostics;
    std::uint64_t diagnosticSequence=0;
    std::chrono::steady_clock::time_point nextPoll{};
    std::uint64_t sceneRevision=0;
    bool closed=false;
    Impl(RuntimeLifecycle& r,GameRuntime& g,AssetDatabase& a):runtime(r),assets(a),host(r,g) {
        lua.open_libraries(sol::lib::base,sol::lib::math,sol::lib::string,sol::lib::table);
        readOnlyFields=lua.create_table();readOnlyFields["id"]=true;
        for(const auto& binding:kScriptBindings)readOnlyFields[binding.name]=true;
        // Lua closures expose the proxy-to-backing references to its collector.
        // Capturing a sol::table in C++ creates an independent registry root.
        auto factory=lua.safe_script(R"(return function(backing, readOnly)
            return {
                __index=function(_, key)
                    if key=='id' then return backing.id() end
                    return backing[key]
                end,
                __newindex=function(_, key, value)
                    if readOnly[key] then error('Script object API fields are read only') end
                    backing[key]=value
                end
            }
        end)",sol::script_pass_on_error);
        if(!factory.valid()){const sol::error failure=factory;throw std::logic_error(failure.what());}
        objectMetadataFactory=factory.get<sol::protected_function>();
    }
    void requireOpen() {if(closed)throw std::logic_error("Script runtime is closed");}
    void error(const std::string& message,const std::string& node={},const std::string& asset={}) {
        if(errors.empty() || errors.back()!=message) {
            if(errors.size()==128)errors.erase(errors.begin());
            errors.push_back(message);RuntimeDiagnostics::instance().warning("script",message);
            StructuredDiagnostic diagnostic;diagnostic.id="lua-"+std::to_string(++diagnosticSequence);diagnostic.source="script.lua";diagnostic.code="ScriptFailed";
            diagnostic.message=message;diagnostic.node=node;diagnostic.asset=asset;
            if(!asset.empty())try{diagnostic.path=assets.resolveReference(asset).u8string();}catch(...){}
            static const std::regex location(":([0-9]+):");std::smatch match;
            if(std::regex_search(message,match,location))try{diagnostic.line=static_cast<unsigned>(std::stoul(match[1].str()));}catch(...){}
            if(diagnostics.size()==128)diagnostics.erase(diagnostics.begin());diagnostics.push_back(std::move(diagnostic));
        }
    }
    sol::table objectTable(const ScriptObject& object) {
        auto backing=lua.create_table();auto proxy=lua.create_table();
        for(const auto& binding:kScriptBindings) {
            const std::string method=binding.name;
            backing.set_function(method,[this,object,method](sol::variadic_args input)->sol::object {
                if(input.size()<1 || input[0].get<sol::object>().get_type()!=sol::type::table)
                    throw std::invalid_argument("Lua object methods require colon invocation");
                Json args=Json::array();
                for(std::size_t index=1;index<input.size();++index)args.push_back(json(input[index].get<sol::object>()));
                const auto result=host.invoke(object,method,args);
                if(method=="find" && !result.is_null())return sol::make_object(lua,objectTable(ScriptBindingHost::decode(result)));
                return luaValue(lua,result);
            });
        }
        backing.set_function("id",[this,object]{return luaValue(lua,host.invoke(object,"id",Json::array()));});
        const auto metadata=objectMetadataFactory(backing,readOnlyFields);
        if(!metadata.valid()){const sol::error failure=metadata;throw std::logic_error(failure.what());}
        proxy[sol::metatable_key]=metadata.get<sol::table>();
        return proxy;
    }
    sol::environment environment(const ScriptObject& object) {
        sol::environment env(lua,sol::create);
        if (watchEnabled) env["editor_watch"] = lua.create_table();
        for(const char* name:{"assert","error","ipairs","pairs","next","select","tonumber","tostring","type"})env[name]=lua[name];
        for(const char* library:{"math","string","table"}) {
            auto copy=lua.create_table();const sol::table source=lua[library];
            for(const auto& entry:source)copy[entry.first]=entry.second;
            env[library]=copy;
        }
        env["_G"]=env;env["self"]=objectTable(object);return env;
    }
    Chunk readChunk(const std::string& reference, const char* extension=nullptr,std::size_t budget=sourceBudget) {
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
    Json decode(const TableSource& table,std::size_t& remaining,lua_data::ModuleBudget& budget) {
        auto data=lua_data::parseDataset<lua_Integer>(table.root.code,remaining);
        for (const auto& module : table.modules) {
            try {
                lua_data::mergeModule(data,budget.decode<lua_Integer>(*module.bytes));
            } catch (const std::exception& failure) {
                throw std::invalid_argument(module.reference+": "+failure.what());
            }
        }
        return data;
    }
    void installPreview(ScriptDatasetSnapshot snapshot) {
        requireOpen();
        if (synchronized || previewDataset)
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
    Module readModule(const std::string& reference,std::size_t remaining,const Module* cached) {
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
    Program source(const std::string& asset,const std::string& librarySet,const Program* cached=nullptr) {
        Program result;
        std::size_t bytes=0;
        if(!librarySet.empty()) {
            result.manifest=readChunk(librarySet,kLuaLibrarySetExtension).code;
            bytes+=result.manifest.size();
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
            for(const auto& reference:set.libraries) {
                auto library=readChunk(reference,".lua");
                bytes+=library.code.size();
                if(bytes>sourceBudget)throw std::runtime_error("Lua library set exceeds one MiB: "+librarySet);
                result.chunks.push_back(std::move(library));
            }
        }
        auto entry=readChunk(asset);
        if(bytes+entry.code.size()>sourceBudget)throw std::runtime_error("Lua script and libraries exceed one MiB: "+asset);
        result.chunks.push_back(std::move(entry));
        return result;
    }
    template<class... Args> bool call(Entry& entry,const std::string& name,Args&&... args) {
        const sol::object function=entry.environment[name];
        if(function.get_type()!=sol::type::nil && function.get_type()!=sol::type::function) {
            error(entry.asset+": callback is not a function: "+name,entry.object.node,entry.asset);entry.active=false;return false;
        }
        if(name=="update")host.beginUpdate();
        else host.beginCallback(name=="init");
        if(function.get_type()==sol::type::nil){host.endCallback(true);return true;}
        sol::protected_function callback=function;
        lua_sethook(lua.lua_state(),instructionLimit,LUA_MASKCOUNT,name=="init"?entry.initializationBudget:100000);
        const sol::protected_function_result result=callback(std::forward<Args>(args)...);
        lua_sethook(lua.lua_state(),nullptr,0,0);host.endCallback(result.valid());
        if(!result.valid()) {
            const sol::error failure=result;error(entry.asset+": "+failure.what(),entry.object.node,entry.asset);entry.active=false;return false;
        }
        return true;
    }
    bool reload(ecs::Entity entity,const std::string& asset,const std::string& librarySet,
                const Program& source) {
        auto existing=entries.find(entity);
        if(existing!=entries.end())existing->second.attemptedSource=source;
        const auto object=host.object(runtime.nodeId(entity));auto env=environment(object);
        lua_data::ModuleBudget moduleBudget;
        if(!source.tables.empty()) {
            auto datasets=lua.create_table();
            std::size_t remaining=lua_data::dataValues;
            for(const auto& [name,file]:source.tables) {
                try {
                    datasets.set(name,datasetValue(lua,decode(file,remaining,moduleBudget)));
                } catch(const std::exception& failure) {
                    error(file.root.reference+": "+failure.what(),object.node,file.root.reference);
                    return false;
                }
            }
            env["datasets"]=datasets;
        }
        for(const auto& file:source.chunks) {
            const sol::load_result loaded=lua.load(file.code,"@"+file.path);
            if(!loaded.valid()){const sol::error failure=loaded;error(file.reference+": "+failure.what(),object.node,file.reference);return false;}
            sol::protected_function chunk=loaded;sol::set_environment(env,chunk);
            lua_sethook(lua.lua_state(),instructionLimit,LUA_MASKCOUNT,100000);
            const sol::protected_function_result result=chunk();lua_sethook(lua.lua_state(),nullptr,0,0);
            if(!result.valid()){const sol::error failure=result;error(file.reference+": "+failure.what(),object.node,file.reference);return false;}
        }
        for(const char* name:{"init","update","trigger","interact","shutdown"}) {
            const sol::object callback=env[name];
            if(callback.get_type()!=sol::type::nil && callback.get_type()!=sol::type::function) {
                error(asset+": invalid callback: "+name,object.node,asset);return false;
            }
        }
        Entry candidate{object,asset,librarySet,source,std::move(env),true};
        // Allow a bounded pass over the verified module values at startup.
        // The normal update, event and shutdown budgets stay constant.
        const auto values=lua_data::moduleValues-moduleBudget.values;
        candidate.initializationBudget+=static_cast<int>((std::min<std::size_t>)(12000000,values*192));
        if(!call(candidate,"init"))return false;
        host.commitInitialization([&] {
            if(existing!=entries.end() && existing->second.active)call(existing->second,"shutdown");
        });
        entries.insert_or_assign(entity,std::move(candidate));return true;
    }
    void synchronize() {
        requireOpen();
        synchronized = true;
        if(sceneRevision!=runtime.sceneRevision()){entries.clear();sceneRevision=runtime.sceneRevision();}
        for(auto it=entries.begin();it!=entries.end();) {
            const auto* component=runtime.world().tryGet<game::Script>(it->first);
            if(!component || !component->enabled || !host.valid(it->second.object)) {
                if(it->second.active && host.valid(it->second.object))call(it->second,"shutdown");
                it=entries.erase(it);
            }else ++it;
        }
        runtime.world().each<game::Script>([&](auto entity,const auto& script) {
            if(!script.enabled || script.asset.empty())return;
            const auto found=entries.find(entity);
            if(found==entries.end() || found->second.asset!=script.asset || found->second.librarySet!=script.librarySet) {
                try {
                    const auto code=source(script.asset,script.librarySet);
                    if(!reload(entity,script.asset,script.librarySet,code) && !entries.count(entity))
                        entries.emplace(entity,Entry{host.object(runtime.nodeId(entity)),script.asset,script.librarySet,code,
                            environment(host.object(runtime.nodeId(entity))),false});
                }catch(const std::exception& failure) {
                    host.cancelInitialization();error(script.asset+": "+failure.what(),runtime.nodeId(entity),script.asset);
                    if(!entries.count(entity))entries.emplace(entity,Entry{host.object(runtime.nodeId(entity)),script.asset,script.librarySet,{},
                        environment(host.object(runtime.nodeId(entity))),false});
                }
            }
        });
    }
    void reloadChanged(bool probe=false) {
        synchronize();
        for(auto& entry:entries) {
            try{
                auto code=source(entry.second.asset,entry.second.librarySet,probe?&entry.second.attemptedSource:nullptr);
                if(code!=entry.second.attemptedSource)
                    reload(entry.first,entry.second.asset,entry.second.librarySet,code);
                else if (probe)
                    entry.second.attemptedSource=std::move(code);
            }
            catch(const std::exception& failure){host.cancelInitialization();error(entry.second.asset+": "+failure.what(),entry.second.object.node,entry.second.asset);}
        }
    }
    void shutdown() noexcept {
        if(closed)return;
        for(auto& entry:entries)try {
            if(entry.second.active && host.valid(entry.second.object))call(entry.second,"shutdown");
        }catch(...){host.cancelInitialization();}
        entries.clear();host.close();closed=true;
    }
};
ScriptRuntime::ScriptRuntime(RuntimeLifecycle& runtime,GameRuntime& game,AssetDatabase& assets)
    :impl_(std::make_unique<Impl>(runtime,game,assets)) {initialize();}
ScriptRuntime::~ScriptRuntime(){shutdown();}
void ScriptRuntime::initialize(){impl_->requireOpen();}
bool ScriptRuntime::setPreviewDataset(ScriptDatasetSnapshot data) {
    impl_->installPreview(std::move(data));
    return true;
}
void ScriptRuntime::fixedStep(double delta) {
    if(!std::isfinite(delta) || delta<0)throw std::invalid_argument("Script step requires a finite nonnegative delta");
    impl_->synchronize();const auto now=std::chrono::steady_clock::now();
    if(now>=impl_->nextPoll){impl_->nextPoll=now+std::chrono::milliseconds(500);impl_->reloadChanged(true);}
    for(auto& entry:impl_->entries)if(entry.second.active)impl_->call(entry.second,"update",delta);
}
void ScriptRuntime::dispatch(const PhysicsEvent& event) {
    impl_->requireOpen();
    for(auto entity:{event.trigger,event.other}) {
        const auto found=impl_->entries.find(entity);
        if(found!=impl_->entries.end() && found->second.active)
            impl_->call(found->second,"trigger",impl_->runtime.nodeId(entity==event.trigger?event.other:event.trigger),event.entered);
    }
}
void ScriptRuntime::reloadChanged(){impl_->reloadChanged();}
void ScriptRuntime::dispatchInteraction(const InteractionTarget& event) {
    impl_->requireOpen();
    if(event.revision!=impl_->runtime.sceneRevision() || impl_->runtime.entity(event.node)!=event.target
        || impl_->runtime.entity(event.actorNode)!=event.actor)return;
    const auto found=impl_->entries.find(event.target);
    if(found!=impl_->entries.end() && found->second.active)impl_->call(found->second,"interact",event.actorNode);
}
void ScriptRuntime::shutdown() noexcept {
    clearWatchReference();
    impl_->shutdown();
}
void ScriptRuntime::enableWatch() {
    impl_->requireOpen();
    if (impl_->synchronized) throw std::logic_error("Enable watch before running scripts");
    impl_->watchEnabled = true;
}
ScriptWatchFrame ScriptRuntime::captureWatch() const {
    ScriptWatchFrame frame;
    if (impl_->closed || !impl_->watchEnabled) return frame;
    frame.enabled = true;
    lua_watch::Reader reader(frame);
    for (const auto& pair : impl_->entries) {
        const auto& entry = pair.second;
        if (!entry.active || !impl_->host.valid(entry.object)) continue;
        if (!reader.inspect(impl_->lua.lua_state(), entry.environment, entry.object.node, entry.asset)) break;
    }
    return frame;
}
void ScriptRuntime::setLevelHandler(std::function<void(std::string)> handler){impl_->host.setLevelHandler(std::move(handler));}
void ScriptRuntime::setLevelSession(LevelSession& levels){impl_->host.setLevelSession(levels);}
void ScriptRuntime::setAudioHandler(std::function<void(ecs::Entity)> handler){impl_->host.setAudioHandler(std::move(handler));}
void ScriptRuntime::setAudioTransport(PresentationRuntime& presentation){impl_->host.setAudioTransport(presentation);}
void ScriptRuntime::setUiHandler(std::function<void(std::string,std::string)> handler){impl_->host.setUiHandler(std::move(handler));}
void ScriptRuntime::setUiProvider(std::function<GameUi*()> provider){impl_->host.setUiProvider(std::move(provider));}
void ScriptRuntime::setSaveStore(std::shared_ptr<ProjectSaveStore> store){impl_->host.setSaveStore(std::move(store));}
void ScriptRuntime::setMediaService(std::shared_ptr<IMediaLibraryService> service){impl_->host.setMediaService(std::move(service));}
std::size_t ScriptRuntime::activeCount() const {
    std::size_t result=0;for(const auto& entry:impl_->entries)if(entry.second.active)++result;return result;
}
const std::vector<std::string>& ScriptRuntime::errors() const{return impl_->errors;}
const std::vector<StructuredDiagnostic>& ScriptRuntime::diagnostics() const{return impl_->diagnostics;}
}
