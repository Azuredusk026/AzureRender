#include "Benchmark.hpp"
#include <iostream>
#include <stdexcept>

int main(int argc,char** argv) {
    try {
        thesis::Options o;
        for(int i=1;i<argc;++i) {
            std::string key=argv[i]; if(key=="--validation") { o.validation=true; continue; }
            if(key=="--present") { o.present=true;continue; }
            if(i+1==argc) throw std::invalid_argument("missing option value"); std::string value=argv[++i];
            auto number=[&]() { size_t used=0; auto n=std::stoul(value,&used); if(used!=value.size() || n>1000000) throw std::invalid_argument("invalid integer"); return uint32_t(n); };
            if(key=="--scene") o.scene=value;
            else if(key=="--group") o.group=value;
            else if(key=="--pose") o.pose=number();
            else if(key=="--view") o.view=number();
            else if(key=="--path") o.path=value; else if(key=="--gpu") o.gpu=value; else if(key=="--complexity") o.complexity=value;
            else if(key=="--capture") o.capturePrefix=value; else if(key=="--renderdoc") o.captureDll=value;
            else if(key=="--shaders") o.shaders=value; else if(key=="--output") o.output=value;
            else if(key=="--width") o.width=number(); else if(key=="--height") o.height=number(); else if(key=="--frames") o.frames=number(); else if(key=="--warmup") o.warmup=number();
            else throw std::invalid_argument("unknown option: "+key);
        }
        if(o.output.empty() || o.shaders.empty() || !o.width || !o.height || o.width>8192 || o.height>8192 || !o.frames || (o.complexity!="low" && o.complexity!="high")) throw std::invalid_argument("invalid workload/output configuration");
        thesis::Benchmark b(o); b.run(); return 0;
    } catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
