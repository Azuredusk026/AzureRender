#include "app/HostValidationSession.hpp"
#include <iostream>
#include <memory>
#include <cstdlib>
using namespace azurerender;
int main(int argc,char** argv) { try {
    if(argc!=3)throw std::invalid_argument("Usage: probe endpoint.json address");
    const auto* token=std::getenv("AZURE_VALIDATION_TEST_TOKEN");
    auto observations = std::make_unique<ObservationRegistry>();std::int64_t frame=0;bool running=true;
    observations->add("engine.frameCount",[&]{return ObservationValue(frame);});
    observations->add("engine.status",[]{return ObservationValue(std::string("running"));});
    ValidationCallbacks callbacks;callbacks.edit=[&](const auto&){running=false;return nlohmann::json(true);};
    HostValidationSession session(std::move(observations), std::move(callbacks));
    session.listen({argv[2],token?token:"",0}, argv[1]);
    const auto limit=ValidationService::Clock::now()+std::chrono::seconds(20);
    while(running&&ValidationService::Clock::now()<limit) { session.pump(static_cast<std::uint64_t>(++frame));std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
    // Give the transport time to deliver the final response before stopping.
    std::this_thread::sleep_for(std::chrono::milliseconds(50));session.stop();return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;} }
