#pragma once
#include "runtime/GameRuntime.hpp"
#include "scripting/BindingDescriptor.hpp"
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <thread>
namespace azurerender {
class ProjectSaveStore;
class IMediaLibraryService;
class LevelSession;
class GameUi;
class PresentationRuntime;
struct ScriptObject {
    ecs::EntityHandle identity;
    std::string node;
    std::uint64_t revision=0;
};
// The language adapters share guards, component metadata and init transactions.
// Callbacks execute on the owner thread; deferred effects retain lifecycle IDs.
class ScriptBindingHost final {
public:
    ScriptBindingHost(RuntimeLifecycle& runtime,GameRuntime& game);
    ScriptObject object(const std::string& node);
    bool valid(const ScriptObject& object);
    nlohmann::json invoke(const ScriptObject&,const std::string&,const nlohmann::json&);
    void beginCallback(bool initialization=false);
    void beginUpdate();
    void beginUpdate(const ScriptObject& caller, std::function<nlohmann::json()> tables = {});
    void endCallback(bool success);
    void commitInitialization(const std::function<void()>& retirement={});
    void cancelInitialization() noexcept;
    void close() noexcept;
    void setLevelHandler(std::function<void(std::string)> handler);
    void setLevelSession(LevelSession&);
    void setAudioHandler(std::function<void(ecs::Entity)> handler);
    void setAudioTransport(PresentationRuntime& presentation);
    void setUiHandler(std::function<void(std::string,std::string)> handler);
    void setUiProvider(std::function<GameUi*()> provider);
    void setSaveStore(std::shared_ptr<ProjectSaveStore>);
    void setMediaService(std::shared_ptr<IMediaLibraryService>);
    static nlohmann::json encode(const ScriptObject&);
    static ScriptObject decode(const nlohmann::json&);
private:
    nlohmann::json readSaveGuarded(const std::string& slot);
    const char* commitSave(const std::string& slot, const std::string& ticket, const nlohmann::json& payload);
    void checkThread() const;
    void guard(const ScriptObject&,bool mutating);
    void effect(std::function<void()>,bool structural=false);
    RuntimeLifecycle& runtime_;
    GameRuntime& game_;
    const std::thread::id owner_=std::this_thread::get_id();
    bool closed_=false,callback_=false,staging_=false,pending_=false;
    bool updating_=false,exitRequested_=false;
    ScriptObject caller_{};
    std::function<nlohmann::json()> readTables_;
    using Key=std::pair<ecs::Entity,std::string>;
    std::map<Key,std::pair<ScriptObject,nlohmann::json>> stagedComponents_;
    std::vector<std::function<void()>> stagedEffects_;
    std::vector<std::function<void()>> stagedStructural_;
    std::set<std::string> stagedSpawns_;
    LevelSession* levels_=nullptr;
    std::function<void(std::string)> level_;
    std::function<void(ecs::Entity)> audio_;
    PresentationRuntime* transport_=nullptr;
    std::function<void(std::string,std::string)> ui_;
    std::function<GameUi*()> uiDocument_;
    std::shared_ptr<ProjectSaveStore> saveStore_;
    struct SaveTicket { std::string slot, id, bytes; };
    std::deque<SaveTicket> saveTickets_;
    std::shared_ptr<IMediaLibraryService> media_;
};
}
