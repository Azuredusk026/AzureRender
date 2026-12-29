#include "gameplay/contracts/SignalBus.hpp"

#include <iostream>
#include <stdexcept>

namespace {
using namespace azurerender::gameplay;
using Json = nlohmann::json;
void check(bool condition,const char* message) { if (!condition) throw std::runtime_error(message); }
template<class F> void reject(F f,const char* message) {
    try { f(); } catch (const std::exception&) { return; }
    throw std::runtime_error(message);
}

SignalBus makeBus() {
    SignalBus bus;
    bus.declare("pickup",TypedFields(Json::parse(R"([{"id":"count","type":"integer","minimum":1}])"),false));
    bus.declare("exit",{});
    bus.subscribe("pickup","store");
    bus.subscribe("pickup","dialogue");
    bus.subscribe("exit","dialogue");
    return bus;
}

void byteCapacity() {
    SignalBus bus;
    const TypedFields schema(Json::parse(R"([{"id":"text","type":"string","maxBytes":4096}])"),false);
    bus.declare("text",schema);
    bus.subscribe("text","hud");
    const Signal note{"text","source",{{"text",std::string(4096,'x')}}};
    for (unsigned i=0;i<513 && bus.tryPublish(note);++i) {}
    const auto count=bus.pending();
    check(count>100 && count<150,"Byte budget did not limit the outstanding deliveries");
    bus.acknowledge("hud");
    check(bus.tryPublish(note) && bus.pending()==count,"Byte budget was not reclaimed");

    // An indivisible broadcast that cannot fit even on an empty bus is a
    // permanent contract error. Asking the caller to retry it would stall.
    SignalBus fanout;
    fanout.declare("text",schema);
    for (int i=0;i<128;++i) fanout.subscribe("text","view"+std::to_string(i));
    reject([&]{(void)fanout.tryPublish(note);},"Impossible fan-out requested a retry");
    check(!fanout.pending(),"Partial oversized fan-out");
}

void exercise() {
    auto bus = makeBus();
    reject([&]{bus.declare("pickup",{});},"Overwrote a contract");
    reject([&]{bus.subscribe("pickup","store");},"Duplicate delivery");
    reject([&]{bus.subscribe("missing","dialogue");},"Unknown topic");
    reject([&]{bus.publish({"pickup","actor",{{"count",1.5}}});},"Untyped value");
    reject([&]{bus.publish({"pickup","actor",{{"count",1},{"other",true}}});},"Open record");
    reject([&]{bus.publish({"pickup","actor",Json::object()});},"Missing required field");
    check(bus.pending()==0,"Failed publish leaked messages");
    bus.publish({"pickup","actor",{{"count",2}}});
    bus.publish({"exit","actor",Json::object()});
    check(bus.pending()==3 && bus.front("store")->fields.at("count")==2 && !bus.front("other"),"Subscription");
    bus.acknowledge("dialogue");
    check(bus.front("dialogue")->topic=="exit" && bus.front("store")->source=="actor","Order or sender");
    auto other = makeBus();
    const auto saved = bus.save();
    other.restore(saved);
    check(other.save()==saved,"Restore order");
    for (const auto& field : {"source","to","topic","fields"}) {
        auto broken=saved;
        broken[1][field]="";
        reject([&]{other.restore(broken);},"Invalid snapshot");
        check(other.save()==saved,"Partial restore");
    }
    other.unsubscribe("pickup","store");
    check(other.pending()==1 && !other.front("store") && bus.front("store"),"Listener lifetime or isolation");
    reject([&]{other.acknowledge("store");},"Acknowledged absent signal");
    // Leave a single slot. An oversized multicast cannot deliver to just one listener.
    auto bounded = makeBus();
    for (int i=0;i<511;++i) bounded.publish({"exit","actor",Json::object()});
    reject([&]{bounded.publish({"pickup","actor",{{"count",2}}});},"Overflow admitted");
    check(!bounded.tryPublish({"pickup","actor",{{"count",2}}}),"Partial admission to a busy bus");
    reject([&]{(void)bounded.tryPublish({"pickup","actor",{{"count",0}}});},"A busy bus hid invalid data");
    check(!bounded.front("store") && bounded.pending()==511,"Partial multicast");
    bounded.acknowledge("dialogue");
    check(bounded.tryPublish({"pickup","actor",{{"count",5}}}),"Retry failed after acknowledgement");
    check(bounded.pending()==512 && bounded.front("store")->fields.at("count")==5,"Failed to reclaim a slot");
}
} // namespace

int main() try {
    exercise();
    byteCapacity();
    std::cout<<"Signal contracts, FIFO fan-out, budgets and snapshot isolation passed\n";
    return 0;
} catch(const std::exception& error) {
    std::cerr<<error.what()<<'\n';
    return 1;
}
