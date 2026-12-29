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
    check(!bounded.front("store") && bounded.pending()==511,"Partial multicast");
    bounded.acknowledge("dialogue");
    bounded.publish({"pickup","actor",{{"count",5}}});
    check(bounded.pending()==512 && bounded.front("store")->fields.at("count")==5,"Failed to reclaim a slot");
}
} // namespace

int main() try {
    exercise();
    std::cout<<"Signal contracts, FIFO fan-out, budgets and snapshot isolation passed\n";
    return 0;
} catch(const std::exception& error) {
    std::cerr<<error.what()<<'\n';
    return 1;
}
