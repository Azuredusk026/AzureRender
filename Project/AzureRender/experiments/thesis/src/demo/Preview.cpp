#include "Demo.hpp"
#include "../Benchmark.hpp"
#include <windows.h>

namespace demo {
static std::string adapter;
std::string gpu() { return adapter; }

Frame render(std::string scene, std::string path, bool outline, int frame, int view) {
    static std::unique_ptr<thesis::Benchmark> active;
    static std::string previous;
    thesis::Options o;
    o.width=1280; o.height=720;
    o.scene=std::filesystem::path("scenes")/(scene+".scene");
    o.group=outline || view==4 ? "C" : "A";
    o.path=path;
    o.shaders="shaders";
    o.validation=GetEnvironmentVariableW(L"THESIS_VALIDATE",nullptr,0)>0;
    auto key=scene+path+o.group;
    if(!active || key!=previous) {
        std::unique_ptr<thesis::Benchmark> candidate;
        auto attempt=[&] {
            candidate=std::make_unique<thesis::Benchmark>(o);
            return candidate->preview(frame,view);
        };
        std::vector<uint8_t> pixels;
        try { pixels=attempt(); }
        catch(const std::exception& e) {
            if(std::string(e.what())!="requested GPU unavailable") throw;
            o.gpu.clear();
            pixels=attempt();
        }
        adapter=candidate->gpu();
        active=std::move(candidate);
        previous=key;
        return {1280,720,std::move(pixels)};
    }
    return {1280,720,active->preview(frame,view)};
}
}
