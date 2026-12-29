#include "scripting/ScriptHostSession.hpp"
#include "runtime/ProjectSaveStore.hpp"
#include "app/ProjectRuntimeAssembly.hpp"
#include <iostream>
#include <stdexcept>
#include <thread>
using namespace azurerender;
using Json=nlohmann::json;
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
int main() try {
    RuntimeLifecycle runtime;SceneDocument scene;SceneNode node;node.id="hero";scene.nodes.push_back(node);
    runtime.loadScene(scene);runtime.start();GameRuntime game(runtime,application::systems(),application::legacyConfiguration());
    auto host=std::make_shared<ScriptBindingHost>(runtime,game);ScriptHostSession session(host);
    const auto api=session.api();const auto object=host->object("hero");
    auto request=Json{{"apiVersion",1},{"object",ScriptBindingHost::encode(object)},
                     {"method","get"},{"arguments",{"azure.transform","translation"}}};
    auto call=[&](const Json& input) {
        const auto bytes=input.dump();std::vector<std::uint8_t> output(kScriptInteropByteLimit);std::uint32_t written=0;
        const auto status=api.invoke(api.session,reinterpret_cast<const std::uint8_t*>(bytes.data()),
            static_cast<std::uint32_t>(bytes.size()),output.data(),static_cast<std::uint32_t>(output.size()),&written);
        require(written<=output.size(),"Interop response exceeded its owned buffer");
        return std::make_pair(status,Json::parse(output.begin(),output.begin()+written));
    };
    const auto initial=call(request);
    require(initial.first==0 && initial.second.at("ok")==true && initial.second.at("value")==Json({0,0,0}),"Real callback must read the shared component host");
    host->beginCallback();request["method"]="set";request["arguments"]={"azure.transform","translation",{1,2,3}};
    const auto encoded=request.dump();std::uint8_t small[4]{};std::uint32_t written=0;
    require(api.invoke(api.session,reinterpret_cast<const std::uint8_t*>(encoded.data()),static_cast<std::uint32_t>(encoded.size()),small,4,&written)!=0,
        "Insufficient output ownership must reject before effects");
    require(runtime.world().tryGet<ecs::TransformComponent>(object.identity.entity)->translation[0]==0,"Rejected output capacity must preserve the component");
    require(call(request).first==0,"Sized interop buffers must execute the mutation");host->endCallback(true);
    require(runtime.world().tryGet<ecs::TransformComponent>(object.identity.entity)->translation[0]==1,"Interop mutation must reach the actual world");
    auto store=std::make_shared<ProjectSaveStore>();
    host->setSaveStore(store);
    auto saveCall=[&](const char* method,const Json& args){
        request["method"]=method;request["arguments"]=args;
        auto result=call(request);
        require(result.first==0 && result.second.at("ok")==true,"Guarded save interop failed");
        return result.second.at("value");
    };
    auto card=[&](){return saveCall("read_save_guarded",{"manual"});};
    const auto vacant=card();
    require(vacant.at(0)=="empty" && vacant.size()==2,"Vacant view was not identified");
    request["method"]="commit_save";request["arguments"]={"manual",vacant[1],4};
    require(call(request).first!=0,"Guarded save mutation must require a runtime callback");
    host->beginCallback(true);
    require(call(request).first!=0,"Guarded publish must not commit inside initialization");
    host->endCallback(false);
    host->beginCallback();
    require(saveCall("commit_save",{"manual",vacant[1],4})=="saved","Fresh creation failed");
    require(saveCall("commit_save",{"manual",vacant[1],0})=="changed","Token was accepted twice");
    const auto before=card();
    require(before.at(0)=="ready" && before.at(2)==4,"Snapshot is missing the displayed payload");
    store->write("manual",5);
    require(saveCall("commit_save",{"manual",before[1],0})=="changed" && store->read("manual")==5,
            "Stale confirmation replaced newer progress");
    const auto current=card();
    require(saveCall("commit_save",{"other",current[1],0})=="changed" && store->read("other").is_null(),
            "A token for another slot was accepted");
    require(saveCall("commit_save",{"manual",current[1],6})=="saved","Valid replacement rejected");
    const auto expiredCard=card();
    for(int i=0;i<8;++i)static_cast<void>(card());
    require(saveCall("commit_save",{"manual",expiredCard[1],7})=="changed","Expired token was accepted");
    store->write("manual",Json{{"unrecognized",true}});
    require(card()==Json::array({"protected"}),"A non-script payload may not be offered for replacement");
    store->write("manual",std::string(800*1024,'x'));
    const auto large=card();
    require(large.at(2).get_ref<const std::string&>().size()==800*1024 &&
            saveCall("commit_save",{"manual",large[1],std::string(800*1024,'y')})=="saved",
            "Two large snapshots must not share a transport packet");
    const auto lastCard=card();
    host->setSaveStore(std::make_shared<ProjectSaveStore>());
    require(saveCall("commit_save",{"manual",lastCard[1],7})=="changed","Changing stores retained a token");
    host->endCallback(true);
    request["apiVersion"]=99;require(call(request).first!=0,"Invalid binding version must reject");
    request["apiVersion"]=1;request["method"]="get";request["arguments"]={"azure.transform","translation"};
    bool foreignRejected=false;std::thread worker([&]{foreignRejected=call(request).first!=0;});worker.join();
    require(foreignRejected,"Saved callbacks must reject a foreign owner thread");
    session.close();const auto expired=call(request);
    require(expired.first!=0 && expired.second.at("ok")==false,"Saved callbacks must reject after session shutdown");
    std::cout<<"Real script interop, output ownership, version, owner thread and expired session passed\n";
    return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
