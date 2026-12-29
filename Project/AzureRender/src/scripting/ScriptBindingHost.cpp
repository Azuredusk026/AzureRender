#include "scripting/ScriptBindingHost.hpp"
#include "runtime/ComponentCodec.hpp"
#include "runtime/GameUi.hpp"
#include "runtime/SceneServices.hpp"
#include "runtime/Layered2DCommands.hpp"
#include "runtime/LevelSession.hpp"
#include "runtime/PresentationRuntime.hpp"
#include "runtime/ProjectSaveStore.hpp"
#include "runtime/IMediaLibraryService.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <set>
#include <stdexcept>
#include <system_error>
namespace azurerender {
using Json=nlohmann::json;
namespace {
// Lua and managed scripts share a dense array representation. Keep the graph
// as the sole authority for names, types and atomic publication.
Json animationPatch(const Json& entries) {
    if (!entries.is_array() || entries.empty() || entries.size() > 128)
        throw std::invalid_argument("Expected one to 128 animation inputs");
    Json values = Json::object();
    for (const auto& pair : entries) {
        if (!pair.is_array() || pair.size() != 2 || !pair[0].is_string())
            throw std::invalid_argument("Expected an animation name and value");
        const auto& name = pair[0].get_ref<const std::string&>();
        if (name.empty() || name.size() > 64 || values.contains(name))
            throw std::invalid_argument("Invalid or duplicate animation input: " + name);
        values[name] = pair[1];
    }
    return values;
}
} // namespace

ScriptBindingHost::ScriptBindingHost(RuntimeLifecycle& runtime,GameRuntime& game)
    : runtime_(runtime),game_(game),saveStore_(std::make_shared<ProjectSaveStore>()) {}

void ScriptBindingHost::checkThread() const {
    if(std::this_thread::get_id()!=owner_)throw std::logic_error("Script host called outside owner thread");
}
ScriptObject ScriptBindingHost::object(const std::string& node) {
    checkThread();if(closed_)throw std::logic_error("Script binding host is closed");
    const auto entity=runtime_.entity(node);
    return {runtime_.world().handle(entity),node,runtime_.sceneRevision()};
}
bool ScriptBindingHost::valid(const ScriptObject& value) {
    checkThread();return !closed_ && value.revision==runtime_.sceneRevision()
        && runtime_.world().valid(value.identity) && runtime_.entity(value.node)==value.identity.entity;
}
void ScriptBindingHost::guard(const ScriptObject& value,bool mutating) {
    if(!valid(value))throw std::runtime_error("Script entity handle is stale");
    if(mutating && !callback_)throw std::runtime_error("Gameplay mutation requires a runtime callback");
}
void ScriptBindingHost::beginCallback(bool initialization) {
    checkThread();if(closed_ || callback_)throw std::logic_error("Script callback lifecycle violation");
    if(initialization && pending_)throw std::logic_error("Script initialization already pending");
    callback_=true;staging_=initialization;
    if(initialization){cancelInitialization();callback_=true;staging_=true;pending_=true;}
}
void ScriptBindingHost::beginUpdate() {
    beginCallback();
    updating_=true;
}
void ScriptBindingHost::beginUpdate(const ScriptObject& caller, std::function<Json()> tables) {
    guard(caller,false);
    auto copy = caller;
    beginUpdate();
    caller_ = std::move(copy);
    readTables_ = std::move(tables);
}

void ScriptBindingHost::endCallback(bool success) {
    checkThread();if(!callback_)throw std::logic_error("Script callback is not active");
    if(success && updating_ && exitRequested_)game_.requestPlayerExit();
    updating_=false;exitRequested_=false;caller_={};readTables_={};
    const bool initialization=staging_;callback_=false;staging_=false;
    if(initialization && !success)cancelInitialization();
}
void ScriptBindingHost::cancelInitialization() noexcept {
    stagedComponents_.clear();stagedEffects_.clear();stagedStructural_.clear();stagedSpawns_.clear();pending_=false;staging_=false;
}
void ScriptBindingHost::commitInitialization(const std::function<void()>& retirement) {
    checkThread();if(!pending_ || callback_ || closed_)throw std::logic_error("No completed script initialization");
    auto& components=runtimeComponentRegistry();
    for(const auto& entry:stagedComponents_) {
        guard(entry.second.first,false);
        if(!components.contains(entry.first.second,runtime_.world(),entry.first.first))
            throw std::runtime_error("Staged script component is unavailable");
        components.validate(entry.first.second,entry.second.second);
    }
    std::map<Key,Json> originals;
    for(const auto& entry:stagedComponents_)
        originals.emplace(entry.first,components.encode(entry.first.second,runtime_.world(),entry.first.first));
    try {
        for(const auto& entry:stagedComponents_)
            components.install(entry.first.second,runtime_.world(),entry.first.first,entry.second.second);
        runtime_.transactionalQueue([&] {
        for(const auto& operation:stagedStructural_)operation();
        if(!stagedEffects_.empty()) {
            auto effects=stagedEffects_;auto* lifecycle=&runtime_;const auto revision=runtime_.sceneRevision();
            runtime_.defer([effects=std::move(effects),lifecycle,revision](auto&) {
                if(lifecycle->sceneRevision()!=revision)return;
                for(const auto& operation:effects)operation();
            });
        }
        });
    }catch(...) {
        for(const auto& entry:originals)components.install(entry.first.second,runtime_.world(),entry.first.first,entry.second);
        cancelInitialization();throw;
    }
    auto committed=std::move(stagedComponents_);cancelInitialization();
    if(retirement) {
        std::exception_ptr failure;
        try{retirement();}catch(...){failure=std::current_exception();}
        // Retirement starts only after a valid commit. Candidate component
        // values retain priority over the retired instance's cleanup writes.
        for(const auto& entry:committed) {
            guard(entry.second.first,false);
            components.install(entry.first.second,runtime_.world(),entry.first.first,entry.second.second);
        }
        if(failure)std::rethrow_exception(failure);
    }
}
void ScriptBindingHost::close() noexcept {
    media_.reset();
    saveTickets_.clear();
    updating_=false;exitRequested_=false;caller_={};readTables_={};
    cancelInitialization();callback_=false;closed_=true;levels_=nullptr;level_={};audio_={};transport_=nullptr;ui_={};uiDocument_={};saveStore_.reset();
}
void ScriptBindingHost::effect(std::function<void()> action,bool structural) {
    if(staging_)(structural?stagedStructural_:stagedEffects_).push_back(std::move(action));else action();
}
void ScriptBindingHost::setLevelHandler(std::function<void(std::string)> handler) {checkThread();level_=std::move(handler);}
void ScriptBindingHost::setLevelSession(LevelSession& levels) {
    checkThread();levels_=&levels;
    level_=[&levels](std::string reference){levels.request(std::move(reference));};
}
void ScriptBindingHost::setAudioHandler(std::function<void(ecs::Entity)> handler) {checkThread();audio_=std::move(handler);}
void ScriptBindingHost::setAudioTransport(PresentationRuntime& presentation) {checkThread();transport_=&presentation;}
void ScriptBindingHost::setUiHandler(std::function<void(std::string,std::string)> handler) {checkThread();ui_=std::move(handler);}
void ScriptBindingHost::setUiProvider(std::function<GameUi*()> provider) {checkThread();uiDocument_=std::move(provider);}
void ScriptBindingHost::setSaveStore(std::shared_ptr<ProjectSaveStore> store) {
    checkThread();
    if(!store)throw std::invalid_argument("Project save store must be available");
    saveTickets_.clear();
    saveStore_=std::move(store);
}
void ScriptBindingHost::setMediaService(std::shared_ptr<IMediaLibraryService> service) {
    checkThread(); media_ = std::move(service);
}
Json ScriptBindingHost::encode(const ScriptObject& object) {
    return {{"entity",object.identity.entity},{"generation",object.identity.generation},
            {"node",object.node},{"revision",object.revision}};
}
ScriptObject ScriptBindingHost::decode(const Json& value) {
    if(!value.is_object() || value.size()!=4 || !value.at("entity").is_number_unsigned()
        || !value.at("generation").is_number_unsigned() || !value.at("revision").is_number_unsigned()
        || !value.at("node").is_string())throw std::invalid_argument("Invalid script object identity");
    const auto entity=value.at("entity").get<std::uint64_t>();
    if(!entity || entity>std::numeric_limits<ecs::Entity>::max())throw std::invalid_argument("Invalid entity range");
    return {{static_cast<ecs::Entity>(entity),value.at("generation").get<std::uint64_t>()},
            value.at("node").get<std::string>(),value.at("revision").get<std::uint64_t>()};
}
// Keep exact file bytes on the host. A small single-use ticket fits the
// script transport even when the old and new payloads are both close to 1 MiB.
Json ScriptBindingHost::readSaveGuarded(const std::string& slot) {
    if (!saveStore_) return Json::array({"protected"});
    ProjectSaveSnapshot view;
    try {
        view=saveStore_->observe(slot);
        if (view.bytes && !view.bytes->empty()) validateScriptValue(view.payload);
    } catch (const std::invalid_argument&) {
        return Json::array({"protected"});
    } catch (const std::system_error&) {
        return Json::array({"protected"});
    }
    if (!view.bytes) return Json::array({"protected"});
    static std::atomic<std::uint64_t> serial{0};
    constexpr std::size_t MaxTickets=8;
    if (saveTickets_.size()==MaxTickets) saveTickets_.pop_front();
    const bool present=!view.bytes->empty();
    saveTickets_.push_back({slot,std::to_string(++serial),std::move(*view.bytes)});
    auto result=Json::array({present ? "ready" : "empty",saveTickets_.back().id});
    if (present) result.push_back(std::move(view.payload));
    return result;
}

const char* ScriptBindingHost::commitSave(const std::string& slot, const std::string& ticket, const Json& payload) {
    if (staging_) throw std::logic_error("Use write_save for staged initialization");
    if (!saveStore_) return "denied";
    const auto it=std::find_if(saveTickets_.begin(),saveTickets_.end(),[&](const SaveTicket& item) {
        return item.id==ticket && item.slot==slot;
    });
    if (it==saveTickets_.end()) return "changed";
    auto bytes=std::move(it->bytes);
    saveTickets_.erase(it);
    try {
        return saveStore_->publishIfCurrent(slot,bytes,payload) ? "saved" : "changed";
    } catch (const std::invalid_argument&) {
        return "denied";
    } catch (const std::system_error&) {
        return "denied";
    }
}

Json ScriptBindingHost::invoke(const ScriptObject& object,const std::string& method,const Json& args) {
    checkThread();
    if(method=="id") {
        if(!args.is_array() || !args.empty())throw std::invalid_argument("Script identity is read only");
        guard(object,false);return object.node;
    }
    const auto& binding=scriptBinding(method);validateScriptArguments(binding,args);
    if(method=="alive")return valid(object);
    guard(object,binding.mutating);
    const auto entity=object.identity.entity;
    if(method=="service") {
        if(!updating_ || staging_ || !valid(caller_))throw std::logic_error("A scene service needs a live update caller");
        const auto* channels=runtime_.world().tryGet<SceneServices>(entity);
        if(!channels)throw std::invalid_argument("Entity does not provide scene services: "+object.node);
        const auto& operation=args[1].get_ref<const std::string&>();
        if(operation.empty() || operation.size()>96)throw std::invalid_argument("Invalid scene operation");
        auto service=channels->get(args[0].get_ref<const std::string&>());
        const SceneServiceCall call{runtime_,game_,caller_.identity,object.identity,
                                    uiDocument_?uiDocument_():nullptr,saveStore_.get(),transport_,readTables_};
        auto result=service->call(call,operation,args[2]);
        validateScriptRecord(result);
        return result;
    }
    if(method=="media_entries") return media_ ? media_->entries(args[0]) : Json::array();
    if(method=="try_media_entries") {
        if(!media_)return Json::array({false,Json::array(),"Media service unavailable"});
        try{return Json::array({true,media_->entries(args[0]),""});}
        catch(const std::exception& error){return Json::array({false,Json::array(),error.what()});}
    }
    if(method=="ui_caption" || method=="ui_reveal" || method=="ui_box" || method=="ui_style_factor" ||
       method=="ui_video" || method=="ui_video_pause" || method=="ui_video_state") {
        if(staging_)throw std::logic_error("Media needs a mounted UI");
        auto* document=uiDocument_ ? uiDocument_() : nullptr;
        if(!document) throw std::runtime_error("Game UI document unavailable");
        const auto& id=args[0].get_ref<const std::string&>();
        if(method=="ui_caption") {
            GameUi::TextFields fields;
            if(!args[2].is_array() || args[2].size()>256) throw std::invalid_argument("Invalid caption fields");
            for(const auto& row:args[2]){
                if(!row.is_array() || row.size()!=2 || !row[0].is_string() ||
                   !(row[1].is_string() || row[1].is_number() || row[1].is_boolean()))
                    throw std::invalid_argument("Expected caption key and scalar value");
                auto val=row[1].is_string()?row[1].get<std::string>():row[1].dump();
                if(!fields.emplace(row[0].get<std::string>(),std::move(val)).second)
                    throw std::invalid_argument("Repeated caption variable");
            }
            const auto result=document->caption(id,args[1].get_ref<const std::string&>(),fields);
            return Json::array({result.first,result.second});
        }
        if(method=="ui_reveal")return document->reveal(id,args[1].get<double>(),args[2].get<double>());
        if(method=="ui_style_factor"){
            document->setStyleFactor(id,args[1].get_ref<const std::string&>(),args[2].get<double>());
            return nullptr;
        }
        if(method=="ui_box"){
            if(!args[1].is_array() || args[1].size()!=4)throw std::invalid_argument("Expected UI rectangle");
            document->setBox(id,args[1].get<std::array<double,4>>());
            return nullptr;
        }
        if(method=="ui_video_state")return document->videoState(id);
        if(method=="ui_video_pause"){document->pauseVideo(id,args[1].get<bool>());return nullptr;}
        const auto& reference=args[1].get_ref<const std::string&>();
        if(reference.empty())return document->playVideo(id,{});
        if(!levels_ || reference.find(":/")==std::string::npos) return false;
        try{return document->playVideo(id,levels_->assets().resolveReference(reference));}
        catch(const std::exception&){return false;}
    }
    if(method=="try_ui_image") {
        if(staging_)throw std::logic_error("Image retry requires a running callback");
        if(!levels_ || !uiDocument_)return false;
        try {
            auto* document=uiDocument_();if(!document)return false;
            const auto reference=args[1].get<std::string>();
            document->setImage(args[0],reference.empty()?std::filesystem::path{}:levels_->assets().resolveReference(reference));
            return true;
        }catch(const std::exception&){return false;}
    }
    if(method=="media_status") return media_ ? media_->status() : Json::array({"unavailable",0,0,0,"Media service unavailable"});
    if(method=="media_import" || method=="media_cancel") {
        if(staging_)throw std::logic_error("Media tasks require a running callback");
        if(!media_)return method=="media_import"?Json(false):Json(nullptr);
        if(method=="media_import")return media_->select(args[0],args[1]);
        media_->cancel();return nullptr;
    }
    auto& components=runtimeComponentRegistry();
    if(method=="find") {
        const auto node=args[0].get<std::string>();
        return runtime_.entity(node)==ecs::kInvalidEntity?Json(nullptr):encode(this->object(node));
    }
    if(method=="interaction_target") {
        const auto& target=game_.interactionTarget();
        return target && target->revision==object.revision && target->actor==entity
            && runtime_.entity(target->node)==target->target ? target->node : std::string();
    }
    if(method=="has")return components.contains(args[0].get<std::string>(),runtime_.world(),entity);
    if(method=="grounded")return game_.physics().grounded(entity);
    if(method=="velocity")return game_.physics().velocity(entity);
    if(method=="action")return game_.input().down(args[0].get<std::string>());
    if(method=="pressed")return game_.input().pressed(args[0].get<std::string>());
    if(method=="take_animation_events") {
        if(staging_)throw std::logic_error("Animation events require a running callback");
        return transport_ ? transport_->takeAnimationEvents(entity) : Json::array();
    }
    if (method=="set_animation_parameter" || method=="trigger_animation" ||
        method=="set_animation_parameters" || method=="set_linked_animation_parameters" ||
        method=="play_animation_state") {
        if (staging_) throw std::logic_error("Animation parameters require a running callback");
        if (!transport_) throw std::logic_error("Animation presentation is unavailable");
        if (method=="play_animation_state") {
            transport_->playAnimationState(entity, args[0].get<std::string>(), animationPatch(args[1]));
            return nullptr;
        }
        if (method=="set_animation_parameters") {
            transport_->setAnimationParameters(entity, animationPatch(args[0]));
            return nullptr;
        }
        if (method=="set_linked_animation_parameters") {
            const auto& nodes = args[0];
            if (!nodes.is_array() || nodes.empty() || nodes.size() >= 128)
                throw std::invalid_argument("Expected one to 127 additional animation nodes");
            std::vector<ecs::Entity> group{entity};
            std::set<ecs::Entity> seen{entity};
            for (const auto& node : nodes) {
                const auto target = runtime_.entity(node.get<std::string>());
                if (target == ecs::kInvalidEntity || !seen.insert(target).second)
                    throw std::invalid_argument("Unknown or duplicate linked animation node");
                group.push_back(target);
            }
            transport_->setLinkedAnimationParameters(group, animationPatch(args[1]));
            return nullptr;
        }
        const auto name = args[0].get<std::string>();
        if (method=="trigger_animation") {
            transport_->setAnimationParameters(entity,{{name,true}},"trigger");
        } else {
            const auto kind = args[1].get<std::string>();
            if (kind!="float" && kind!="int" && kind!="bool")
                throw std::invalid_argument("Expected animation parameter kind float, int or bool");
            transport_->setAnimationParameters(entity,{{name,args[2]}},kind);
        }
        return nullptr;
    }
    if(method=="audio_playing")return transport_ && transport_->playing(entity);
    if(method=="audio_position")return transport_ ? transport_->audioPosition(entity) : 0.0;
    if(method=="audio_envelope")return transport_ ? transport_->audioEnvelope(entity) : 0.0;
    if(method=="try_audio_play") {
        if(staging_)throw std::logic_error("Audio retry requires a running callback");
        try {
            if(audio_)audio_(entity);
            else if(transport_)transport_->play(entity);
            else return false;
            return true;
        } catch(const std::exception&) { return false; }
    }
    if(method=="local_datetime")return game_.localDateTime();
    if(method=="request_player_exit") {
        if(!updating_)throw std::logic_error("Player exit requires an update callback");
        exitRequested_=true;
        return nullptr;
    }
    if(method=="read_save_guarded")return readSaveGuarded(args[0].get_ref<const std::string&>());
    if(method=="commit_save")
        return commitSave(args[0].get_ref<const std::string&>(),args[1].get_ref<const std::string&>(),args[2]);
    if(method=="read_save")
        return saveStore_ ? saveStore_->read(args[0].get<std::string>()) : Json(nullptr);
    if(method=="try_write_save") {
        if(staging_)throw std::logic_error("Use write_save for staged initialization");
        if(!saveStore_)return false;
        try {
            saveStore_->write(args[0].get<std::string>(),args[1]);
            return true;
        } catch(const std::invalid_argument&) {
            return false;
        } catch(const std::system_error&) {
            return false;
        }
    }
    if(method=="level_ready")return levels_ && levels_->preloaded(args[0].get<std::string>());
    if(method=="level_load_error")return levels_ ? levels_->lastError() : std::string();
    if (method == "ui_repeat" || method == "ui_row" || method == "ui_request_preview" ||
        method == "ui_preview" || method == "ui_bitmap") {
        if (staging_) throw std::logic_error("UI rows and preview require a mounted document");
        auto* ui = uiDocument_ ? uiDocument_() : nullptr;
        if (method == "ui_request_preview") return ui && ui->requestPreview();
        if (!ui) throw std::runtime_error("Game UI document unavailable");
        if (method == "ui_preview") return ui->preview();
        const auto id = args[0].get<std::string>();
        if (method == "ui_row") return ui->selectedRow(id);
        if (method == "ui_bitmap") return ui->setBitmap(id, args[1].get_ref<const std::string&>());
        const double count = args[1].get<double>();
        if (count < 0 || count > 512 || std::floor(count) != count)
            throw std::invalid_argument("Expected UI row count in [0,512]");
        ui->repeatRows(id, static_cast<unsigned>(count));
        return nullptr;
    }
    if(method=="ui_value"){
        const auto* document=uiDocument_ ? uiDocument_() : nullptr;
        if(!document)throw std::runtime_error("Game UI document unavailable");
        return document->formValue(args[0].get<std::string>());
    }
    if(method=="get" || method=="set") {
        const auto type=args[0].get<std::string>(),field=args[1].get<std::string>();
        const Key key{entity,type};
        auto data=staging_ && stagedComponents_.count(key)?stagedComponents_.at(key).second
            :components.encode(type,runtime_.world(),entity);
        if(method=="get")return data.at("data").at(field);
        components.validateWrite(type,field,args[2],false);data["data"][field]=args[2];components.validate(type,data);
        if(staging_)stagedComponents_[key]={object,std::move(data)};
        else components.install(type,runtime_.world(),entity,data);
    } else if(method=="move") {
        const float x=args[0].get<float>(),z=args[1].get<float>();const bool jump=args[2].get<bool>();
        if(!std::isfinite(x) || !std::isfinite(z))throw std::invalid_argument("Character motion must fit finite floats");
        auto* game=&game_;effect([game,entity,x,z,jump]{game->move(entity,{x,z,jump});});
    } else if(method=="spawn") {
        SceneNode node;node.id=args[0].get<std::string>();node.resourceId=args[1].get<std::string>();node.visible=!node.resourceId.empty();
        ecs::TransformComponent defaults;const auto& registry=components.metadata();
        auto data=registry.encode("azure.transform",&defaults);data["data"]["translation"]=args[2];
        registry.decode("azure.transform",&defaults,data);node.translation=defaults.translation;
        runtime_.validateSpawn(node);
        if(staging_ && !stagedSpawns_.insert(node.id).second)throw std::invalid_argument("Duplicate staged spawn identity");
        auto* lifecycle=&runtime_;effect([lifecycle,node]{lifecycle->deferSpawn(node);},true);
    } else if(method=="destroy" || method=="remove_component") {
        const auto type=method=="remove_component"?args[0].get<std::string>():std::string();
        if(!type.empty()) {
            if(type=="azure.transform" || type=="azure.renderable")throw std::invalid_argument("Structural identity components are required");
            static_cast<void>(components.describe(type));
        }
        auto* lifecycle=&runtime_;
        effect([lifecycle,object,type,method]{
            lifecycle->defer([lifecycle,object,type,method](auto& world){
                if(lifecycle->sceneRevision()!=object.revision || !world.valid(object.identity)
                    || lifecycle->entity(object.node)!=object.identity.entity)return;
                if(method=="destroy")world.destroyEntity(object.identity.entity);
                else runtimeComponentRegistry().remove(type,world,object.identity.entity);
            });
        },true);
    } else if(method=="load_level") {
        if(!level_)throw std::runtime_error("Level request handler unavailable");
        const auto reference=args[0].get<std::string>();effect([handler=level_,reference]{handler(reference);});
    } else if(method=="preload_level" || method=="cancel_level_load") {
        if(!levels_)throw std::runtime_error("Level session unavailable");
        auto* levels=levels_;
        if(method=="preload_level"){
            const auto reference=args[0].get<std::string>();
            effect([levels,reference]{levels->preload(reference);});
        }else effect([levels]{levels->cancelPending();});
    } else if(method=="audio_play" && audio_) {
        effect([handler=audio_,entity]{handler(entity);});
    } else if(method=="audio_play" || method=="audio_stop" || method=="audio_pause") {
        if(!transport_)throw std::runtime_error("Audio transport unavailable");
        const bool paused=method=="audio_pause" && args[0].get<bool>();
        effect([transport=transport_,entity,method,paused] {
            if(method=="audio_play")transport->play(entity);
            else if(method=="audio_stop")transport->stop(entity);
            else transport->pause(entity,paused);
        });
    } else if(method=="ui_layers") {
        auto* document = uiDocument_ ? uiDocument_() : nullptr;
        const auto scene = document ? document->layers() : nullptr;
        if (!scene) throw std::runtime_error("ui_layers requires an active .azure2d v2 document");
        if (staging_) {
            // Invalid init commands must fail the protected callback, not the
            // deferred queue on the following frame. Replay only on this mount.
            Layered2DState scratch;
            applyLayered2DCommands(*scene, scratch, args[0]);
            effect([provider=uiDocument_, scene, commands=args[0]] {
                if (auto* current = provider(); current && current->layers() == scene)
                    applyLayered2DCommands(*scene, current->layeredState(), commands);
            });
        } else {
            applyLayered2DCommands(*scene, document->layeredState(), args[0]);
        }
    } else if(method=="ui_image") {
        if(!levels_ || !uiDocument_)throw std::runtime_error("Image UI services unavailable");
        const auto id=args[0].get<std::string>(),reference=args[1].get<std::string>();
        const auto path=reference.empty()?std::filesystem::path{}:levels_->assets().resolveReference(reference);
        effect([provider=uiDocument_,id,path]{if(auto* document=provider())document->setImage(id,path);});
    } else if(method=="ui_text") {
        if(!ui_)throw std::runtime_error("UI handler unavailable");
        const auto id=args[0].get<std::string>(),text=args[1].get<std::string>();effect([handler=ui_,id,text]{handler(id,text);});
    } else if(method=="ui_class") {
        if(!uiDocument_)throw std::runtime_error("Game UI provider unavailable");
        const auto id=args[0].get<std::string>(), name=args[1].get<std::string>();
        const auto enabled=args[2].get<bool>();
        effect([provider=uiDocument_,id,name,enabled]{if(auto* document=provider())document->setClass(id,name,enabled);});
    } else if(method=="ui_focus" || method=="ui_reset_scroll") {
        if(!uiDocument_)throw std::runtime_error("Game UI provider unavailable");
        const auto id=args[0].get<std::string>();
        effect([provider=uiDocument_,id,method]{
            if(auto* document=provider()){
                if(method=="ui_focus")document->focus(id);
                else document->resetScroll(id);
            }
        });
    } else if(method=="ui_set_value" || method=="ui_visible") {
        if(!uiDocument_)throw std::runtime_error("Game UI provider unavailable");
        const auto id=args[0].get<std::string>();
        effect([provider=uiDocument_,id,value=args[1],method]{
            if(auto* document=provider()){
                if(method=="ui_set_value")document->setFormValue(id,value.get<std::string>());
                else document->setVisible(id,value.get<bool>());
            }
        });
    } else if(method=="write_save") {
        if(!saveStore_)throw std::runtime_error("Project save store unavailable");
        const auto slot=args[0].get<std::string>();
        effect([store=saveStore_,slot,payload=args[1]] {store->write(slot,payload);});
    } else throw std::logic_error("Binding description has no host operation: "+method);
    return nullptr;
}
}
