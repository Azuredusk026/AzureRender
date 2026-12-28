#include "scripting/ScriptBindingHost.hpp"
#include "app/ProjectRuntimeAssembly.hpp"
#include "runtime/ComponentCodec.hpp"
#include "runtime/IMediaLibraryService.hpp"
#include <iostream>
#include <stdexcept>
using namespace azurerender;
using Json=nlohmann::json;
namespace {
void check(bool value,const char* message) { if(!value)throw std::runtime_error(message); }
template<class F> void rejects(F call,const char* message) {
    bool rejected=false;try{call();}catch(const std::exception&){rejected=true;}
    check(rejected,message);
}
void entityLifetimes() {
    ecs::World world;
    const auto id=world.createEntity();const auto original=world.handle(id);
    check(world.valid(original),"Fresh entity handle must be valid");
    world.destroyEntity(id);const auto reused=world.createEntity();
    check(id==reused && !world.valid(original),"Numeric reuse must invalidate the original handle");
    const auto second=world.handle(reused);world.clear();world.createEntity();
    check(!world.valid(second),"Clear and rebuild must invalidate the original identity");
    const auto current=world.handle(id);ecs::World other;other.createEntity();
    check(!other.valid(current),"Another world cannot accept a foreign entity identity");
    world.swap(other);
    check(!world.valid(current) && other.valid(current),"Swap must transfer identities with their entities");
}
void sessionCalendar() {
    RuntimeLifecycle runtime;
    SceneDocument scene; SceneNode node; node.id="calendar"; scene.nodes.push_back(node);
    runtime.loadScene(scene); runtime.start();
    GameRuntime game(runtime), other(runtime);
    ScriptBindingHost host(runtime,game);
    const auto calendar=host.object("calendar");
    auto read=[&]{return host.invoke(calendar,"local_datetime",Json::array()).get<std::string>();};
    check(!game.localDateTimePinned() && read().size()==14,"A project must start on system time");
    for(const char* stamp:{"00010101000000","20000229125959","20241231235959","20250101000000","99991231235959"}) {
        game.pinLocalDateTime(stamp);
        check(read()==stamp && game.localDateTimePinned(),"Calendar must be visible through script bindings");
    }
    game.pinLocalDateTime("20280229034500");
    for(const char* bad:{"","2028-02-29","2028120100000Z","00000101000000","19000229000000","21000229000000",
                         "20280001000000","20281301000000","20280100000000","20280431000000","20280230000000",
                         "20280229240000","20280229236000","20280229235960","202802292359591"}) {
        rejects([&]{game.pinLocalDateTime(bad);},"Expected an invalid calendar value");
        check(read()=="20280229034500","Failed updates must keep the previous stamp");
    }
    game.advance(.2);
    check(read()=="20280229034500" && !other.localDateTimePinned(),"Calendar must be session-local and stable");
    game.useSystemDateTime();
    check(!game.localDateTimePinned() && read().size()==14,"Cannot restore the system clock source");
}
void playerExit() {
    RuntimeLifecycle runtime;
    SceneDocument scene;SceneNode node;node.id="menu";scene.nodes.push_back(node);
    runtime.loadScene(scene);runtime.start();
    GameRuntime game(runtime),other(runtime);
    ScriptBindingHost host(runtime,game);
    const auto menu=host.object("menu");
    auto request=[&]{host.invoke(menu,"request_player_exit",Json::array());};
    rejects(request,"A request needs an active callback");
    for(bool initialization:{true,false}) {
        host.beginCallback(initialization);
        rejects(request,"Initialization and non-update callbacks cannot end the session");
        host.endCallback(false);
    }
    host.beginUpdate();request();
    check(!game.takePlayerExitRequest(),"An incomplete update may not close a window");
    host.endCallback(false);
    host.beginUpdate();host.endCallback(true);
    check(!game.takePlayerExitRequest(),"A failed update must discard its pending request");
    host.beginUpdate();request();request();host.endCallback(true);
    check(!other.takePlayerExitRequest() && game.takePlayerExitRequest() && !game.takePlayerExitRequest(),
          "Exit requests must be coalesced and scoped to the session");
    host.beginUpdate();request();host.close();
    check(!game.takePlayerExitRequest(),"Destroying the host must discard an incomplete update");
}
void bindings() {
    RuntimeLifecycle runtime;SceneDocument scene;
    for(const auto* id:{"hero","target"}){SceneNode node;node.id=id;scene.nodes.push_back(node);}
    runtime.loadScene(scene);runtime.start();
    GameRuntime game(runtime,application::systems(),application::legacyConfiguration());
    ScriptBindingHost host(runtime,game);
    struct Media final : IMediaLibraryService {
        bool selected=false, cancelled=false, unavailable=false;
        bool select(const std::string& kind,bool directory) override { selected=kind=="music"&&!directory;return selected; }
        Json entries(const std::string&) const override {if(unavailable)throw std::runtime_error("Newer media version");return Json::array({Json::array({"id","title","media:/music/id",true})});}
        Json status() override {return Json::array({"idle",0,0,0,""});}
        void cancel() override {cancelled=true;}
    };
    auto media=std::make_shared<Media>();host.setMediaService(media);
    const auto hero=host.object("hero"),target=host.object("target");
    check(host.invoke(hero,"id",Json::array())=="hero","Object identity must be readable");
    check(host.invoke(hero,"media_entries",{"music"})[0][2]=="media:/music/id","Media queries must use the injected shared service");
    check(host.invoke(hero,"try_media_entries",{"music"})[0]==true,"Recoverable media queries must retain the shared snapshot");
    media->unavailable=true;
    check(host.invoke(hero,"try_media_entries",{"music"})==Json::array({false,Json::array(),"Newer media version"}),"Media query failures must preserve a typed result and diagnostic");
    media->unavailable=false;
    host.beginCallback();
    check(host.invoke(hero,"try_ui_image",{"preview","media:/images/missing"})==false,"Unavailable image services must return a recoverable result");
    host.endCallback(true);
    rejects([&]{host.invoke(hero,"media_import",{"music",false});},"Media import requires an active runtime callback");
    host.beginCallback(true);
    rejects([&]{host.invoke(hero,"try_ui_image",{"preview","media:/images/missing"});},"Image retry cannot escape a staged initialization");
    rejects([&]{host.invoke(hero,"media_import",{"music",false});},"Media selection cannot escape a staged initialization");
    host.endCallback(false);host.beginCallback();
    check(host.invoke(hero,"media_import",{"music",false})==true&&media->selected,"Media selection must use the injected production operation");
    host.invoke(hero,"media_cancel",Json::array());
    check(media->cancelled&&host.invoke(hero,"media_status",Json::array())[0]=="idle","Media cancellation and status must share one service");
    host.endCallback(true);
    rejects([&]{host.invoke(hero,"set",{"azure.transform","translation",{1,2,3}});},"Mutation outside a callback must fail");
    rejects([&]{host.invoke(hero,"find",{true});},"Wrong binding parameter type must fail");
    rejects([&]{host.invoke(hero,"id",{"other"});},"Object identity must be read only");
    host.beginCallback(true);
    host.invoke(target,"set",{"azure.transform","translation",{2,3,4}});
    check(host.invoke(target,"get",{"azure.transform","translation"})==Json({2,3,4}),"Initialization must read its staged value");
    host.endCallback(false);
    check(runtime.world().tryGet<ecs::TransformComponent>(runtime.entity("target"))->translation[0]==0,"Failed initialization must isolate cross-entity properties");
    host.beginCallback(true);host.invoke(target,"set",{"azure.transform","translation",{2,3,4}});
    host.endCallback(true);host.commitInitialization();
    check(runtime.world().tryGet<ecs::TransformComponent>(runtime.entity("target"))->translation[0]==2,"Successful initialization must commit staged properties");
    rejects([&]{host.invoke(hero,"try_audio_play",Json::array());},"Audio retry requires a callback");
    host.beginCallback(true);
    rejects([&]{host.invoke(hero,"try_audio_play",Json::array());},"Synchronous audio retry rejects staged initialization");
    host.endCallback(false);
    host.beginCallback();
    check(host.invoke(hero,"try_audio_play",Json::array())==false,"Unavailable audio returns a recoverable result");
    check(host.invoke(hero,"audio_envelope",Json::array())==0.0,"An unbound voice must return a silent envelope");
    host.setAudioHandler([](ecs::Entity){throw std::runtime_error("Audio unavailable");});
    check(host.invoke(hero,"try_audio_play",Json::array())==false,"Playback errors remain recoverable");
    host.setAudioHandler([](ecs::Entity){});
    check(host.invoke(hero,"try_audio_play",Json::array())==true,"Available playback reports success");
    host.endCallback(true);
    unsigned deliveries=0;host.setUiHandler([&](std::string,std::string){++deliveries;throw std::runtime_error("Host delivery failed");});
    host.beginCallback(true);host.invoke(hero,"ui_text",{"status","初始化消息"});host.endCallback(true);
    host.commitInitialization();
    check(deliveries==0,"Initialization host events must be delivered at the committed runtime boundary");
    rejects([&]{runtime.beginFrame(0);},"Host delivery failures must be observable at the runtime boundary");
    check(deliveries==1,"Committed host event must execute exactly once");
    host.beginCallback(true);host.invoke(hero,"ui_text",{"status","取消消息"});host.endCallback(false);runtime.beginFrame(0);
    check(deliveries==1,"Failed candidate must cancel staged host effects");
    host.beginCallback(true);host.invoke(target,"set",{"azure.transform","translation",{77,0,0}});
    host.invoke(hero,"spawn",{"candidate-before-conflict","",{0,0,0}});
    host.invoke(hero,"spawn",{"reserved-conflict","",{0,0,0}});host.endCallback(true);
    SceneNode reserved;reserved.id="reserved-conflict";runtime.deferSpawn(reserved);
    rejects([&]{host.commitInitialization();},"A reservation conflict must reject candidate commit");
    check(runtime.world().tryGet<ecs::TransformComponent>(target.identity.entity)->translation[0]==2,"Commit failure must restore installed properties");
    runtime.beginFrame(0);
    check(runtime.entity("reserved-conflict")!=ecs::kInvalidEntity && runtime.entity("candidate-before-conflict")==ecs::kInvalidEntity,
        "Failed commit must restore the original queue and spawn reservations");
    RuntimeLifecycle replacement;replacement.loadScene(scene);runtime.world().swap(replacement.world());
    check(!host.valid(target),"Same scene and same node name cannot revive an old object handle");
    rejects([&]{host.invoke(target,"get",{"azure.transform","translation"});},"World replacement must reject the saved object");
    const auto fresh=host.object("target");host.close();
    check(!host.valid(fresh),"Closing the binding host must invalidate all session objects");
}
}
int main() try {
    entityLifetimes();sessionCalendar();playerExit();bindings();
    std::cout<<"Script entity identities, binding permissions and shared initialization transactions passed\n";
    return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
