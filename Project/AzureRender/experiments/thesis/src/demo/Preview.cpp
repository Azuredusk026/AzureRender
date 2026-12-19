#include "Demo.hpp"
#include "../Benchmark.hpp"
#define NOMINMAX
#include "Results.hpp"

namespace demo {
static std::string adapter;
static bool playback=false;
void offline(bool enable) { playback=enable; }
bool offline() { return playback; }

static std::filesystem::path sceneFile(const std::string& scene) {
    if(scene=="private") {
        wchar_t file[32768];
        auto n=GetEnvironmentVariableW(L"THESIS_PRIVATE_SCENE",file,32768);
        if(n && n<32768) return file;
        return {};
    }
    return std::filesystem::path("scenes")/(scene+".scene");
}
bool hasPrivate() {
    std::error_code ec;
    return std::filesystem::is_regular_file(sceneFile("private"),ec);
}
int frameCount(std::string scene) {
    if(scene!="fox") return 120;
    uint32_t header[3]{};
    std::ifstream file(sceneFile(scene),std::ios::binary);
    if(!file.read(reinterpret_cast<char*>(header),sizeof(header)) ||
       header[0]!=0x31505946 || header[1]!=1 || header[2]!=35)
        throw std::runtime_error("Fox Run scene missing or incompatible");
    return int(header[2]);
}

static Frame replay(const std::string& scene,const std::string& path,bool outline,int view) {
    const std::string base="replay/";
    std::istringstream index(Results::check("frames.txt",Results::read("frames.sha256",base),base));
    auto key=scene+"-"+path+"-"+(outline?"C":"A")+"-"+std::to_string(view);
    std::string id,sha;
    while(index>>id>>sha) if(id==key && sha.size()==64 &&
             sha.find_first_not_of("0123456789abcdef")==std::string::npos) {
        auto rgba=Results::check(sha+".rgba",sha,base);
        if(rgba.size()==1280*720*4) return {1280,720,{rgba.begin(),rgba.end()}};
    }
    throw std::runtime_error("Missing verified frame: "+key);
}
std::string gpu() { return adapter; }

Frame render(std::string scene, std::string path, bool outline, int frame, int view) {
    if(playback) return replay(scene,path,outline,view);
    static HMODULE loader=LoadLibraryW(L"vulkan-1.dll");
    if(!loader) throw std::runtime_error("Vulkan loader unavailable. Press L for offline replay.");
    static std::unique_ptr<thesis::Benchmark> active;
    static std::string previous;
    thesis::Options o;
    o.width=1280; o.height=720;
    o.scene=sceneFile(scene);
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
