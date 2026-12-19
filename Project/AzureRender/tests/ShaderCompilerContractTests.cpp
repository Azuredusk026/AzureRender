#include "devtools/ShaderHotReloader.hpp"
#include "devtools/ShaderCompileJob.hpp"
#include <nlohmann/json.hpp>
#include <chrono>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <thread>
using namespace azurerender;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
template<class F>void rejects(F op){bool failed=false;try{op();}catch(const std::exception&){failed=true;}require(failed,"Invalid compiler configuration accepted");}
void write(const std::filesystem::path& path,const std::string& text){std::ofstream f(path,std::ios::binary);f<<text;if(!f)throw std::runtime_error("Cannot save compiler fixture");}
std::string read(const std::filesystem::path& path){
    std::ifstream f(path,std::ios::binary|std::ios::ate);const auto length=f.tellg();
    require(length>=0&&static_cast<std::uint64_t>(length)<=static_cast<std::uint64_t>(std::numeric_limits<std::streamsize>::max()),
        "Compiler output unavailable or cannot be represented by the stream");
    std::string value(static_cast<std::size_t>(length),'\0');f.seekg(0);
    require(bool(f.read(value.data(),static_cast<std::streamsize>(length)))&&f.peek()==std::char_traits<char>::eof()&&!f.bad(),
        "Compiler output changed during comparison");
    return value;
}
int snapshotTiming(const char* config){
    const auto options=loadShaderReloadOptions(config);ShaderSourceSnapshot snapshot;nlohmann::json times=nlohmann::json::array();
    const auto elapsed=[](auto start){return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();};
    for(unsigned i=0;i<3;++i){const auto start=std::chrono::steady_clock::now();snapshot=snapshotShaders(options);times.push_back(elapsed(start));}
    std::size_t bytes=0;for(const auto& entry:snapshot.files)bytes+=entry.second.size();
    std::uint64_t ranged=14695981039346656037ULL,pointer=ranged;
    auto start=std::chrono::steady_clock::now();for(const auto& entry:snapshot.files)for(const unsigned char c:entry.second){ranged^=c;ranged*=1099511628211ULL;}const auto rangedMs=elapsed(start);
    start=std::chrono::steady_clock::now();for(const auto& entry:snapshot.files){auto p=reinterpret_cast<const unsigned char*>(entry.second.data());const auto end=p+entry.second.size();for(;p!=end;++p){pointer^=*p;pointer*=1099511628211ULL;}}const auto pointerMs=elapsed(start);require(ranged==pointer,"Byte pointer hash differs from ranged hash");
    start=std::chrono::steady_clock::now();for(const auto& entry:snapshot.files){std::ifstream stream(options.sourceRoot/entry.first,std::ios::binary);
        require(std::string(std::istreambuf_iterator<char>(stream),std::istreambuf_iterator<char>())==entry.second,"Stream source read differs");};const auto streamMs=elapsed(start);
    start=std::chrono::steady_clock::now();for(const auto& entry:snapshot.files){std::ifstream f(options.sourceRoot/entry.first,std::ios::binary|std::ios::ate);const auto size=f.tellg();require(size>=0,"Cannot size source read");std::string value(static_cast<std::size_t>(size),'\0');f.seekg(0);f.read(value.data(),static_cast<std::streamsize>(value.size()));require(bool(f)&&value==entry.second,"Block source read differs");}const auto blockMs=elapsed(start);
    std::cout<<nlohmann::json{{"programs",options.programs.size()},{"files",snapshot.files.size()},{"bytes",bytes},{"fingerprint",snapshot.fingerprint},{"snapshotMilliseconds",times},
        {"rangeHashMilliseconds",rangedMs},{"pointerHashMilliseconds",pointerMs},{"streamReadMilliseconds",streamMs},{"blockReadMilliseconds",blockMs},{"hashesExact",true},{"sourceBytesExact",true}}.dump(2)<<'\n';return 0;
}
void wait(ShaderHotReloader& service){const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(12);
    while(service.status().state==ShaderReloadState::Compiling){service.poll();require(std::chrono::steady_clock::now()<deadline,"Compiler fixture exceeded deadline");std::this_thread::sleep_for(std::chrono::milliseconds(5));}}
}
int main(int argc,char** argv)try{
    if(argc==3&&std::string(argv[1])=="--snapshot-timing")return snapshotTiming(argv[2]);
    if(argc==4&&std::string(argv[1])=="--compile-catalog"){
        auto options=loadShaderReloadOptions(argv[2]);
        options.scratchRoot=std::filesystem::absolute(std::filesystem::u8path(argv[3]));
        const auto snapshot=snapshotShaders(options);const std::atomic<bool> cancelled{false};
        const auto start=std::chrono::steady_clock::now();
        const auto result=compileShaderCandidate(options,snapshot,1,cancelled);
        std::size_t exact=0;
        if(result.passed)for(const auto& program:options.programs)
            if(read(result.candidate.directory/program.output)==read(options.binaryRoot/program.output))++exact;
        const nlohmann::json report={{"status",result.passed&&exact==options.programs.size()?"passed":"failed"},
            {"programs",options.programs.size()},{"byteExactPrograms",exact},{"passed",result.passed},
            {"cancelled",result.cancelled},{"diagnostic",result.diagnostic},{"timeoutMs",options.timeoutMs},
            {"elapsedSeconds",std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count()},
            {"fingerprint",snapshot.fingerprint}};
        write(options.scratchRoot/"result.json",report.dump(2)+"\n");std::cout<<report.dump()<<'\n';
        return result.passed&&exact==options.programs.size()?0:1;
    }
    require(argc==4,"Expected generated descriptor, DXC and new work directory");
    const auto generated=loadShaderReloadOptions(argv[1]);const auto complete=snapshotShaders(generated);
    require(!complete.files.empty()&&!complete.fingerprint.empty(),"Complete source snapshot is empty");
    const auto root=std::filesystem::absolute(std::filesystem::u8path(argv[3]));require(std::filesystem::create_directory(root),"Compiler work directory must be new");
    std::filesystem::create_directory(root/"source");std::filesystem::create_directory(root/"verified");
    write(root/"source/probe.comp","#version 450\nlayout(local_size_x=1) in;layout(binding=0) buffer Output {uint value;};void main(){value=7;}\n");
    const std::string hlsl="RWStructuredBuffer<uint> output:register(u0);[numthreads(1,1,1)]void main(){output[0]=VALUE;}\n";write(root/"source/probe.hlsl",hlsl);
    const std::vector<std::string> arguments{"-spirv","-T","cs_6_0","-E","main","-HV","2018","-fspv-target-env=vulkan1.1","-Od"};
    nlohmann::json descriptor={{"schemaVersion",1},{"sourceRoot","source"},{"binaryRoot","empty"},{"scratchRoot","candidates"},{"compiler",generated.compiler.u8string()},
        {"programs",{{{"source","probe.comp"},{"output","probe.comp.spv"}},{{"source","probe.hlsl"},{"output","probe.hlsl.spv"},{"defines",{"VALUE=7u"}},
        {"compiler",std::filesystem::absolute(std::filesystem::u8path(argv[2])).u8string()},{"arguments",arguments},{"outputOption","-Fo"}}}}};
    write(root/"reload.json",descriptor.dump(2));const auto options=loadShaderReloadOptions(root/"reload.json");
    require(options.programs[1].compiler==std::filesystem::absolute(std::filesystem::u8path(argv[2]))&&options.programs[1].arguments==arguments&&options.programs[1].outputOption=="-Fo","Per-program compiler descriptor differs");
    const auto snapshot=snapshotShaders(options);auto changed=options;changed.programs[1].arguments.push_back("-DUNUSED=1");require(snapshotShaders(changed).fingerprint!=snapshot.fingerprint,"Compiler arguments must participate in fingerprint");
    changed=options;changed.programs[1].compiler=root/"missing compiler.exe";require(snapshotShaders(changed).fingerprint!=snapshot.fingerprint,"Compiler identity must participate in fingerprint");
    changed=options;changed.programs[1].outputOption="-o";require(snapshotShaders(changed).fingerprint!=snapshot.fingerprint,"Output option must participate in fingerprint");
    changed=options;changed.programs[1].arguments.assign(65,"-Od");rejects([&]{snapshotShaders(changed);});
    changed=options;changed.programs[1].arguments={std::string(4097,'x')};rejects([&]{snapshotShaders(changed);});
    changed=options;changed.programs[1].outputOption="--unknown";rejects([&]{snapshotShaders(changed);});
    changed=options;changed.programs.clear();for(unsigned i=0;i<512;++i){auto program=options.programs[0];program.output="probe-"+std::to_string(i)+".spv";changed.programs.push_back(program);}require(!snapshotShaders(changed).fingerprint.empty(),"512 bounded programs must be supported");
    changed.programs.push_back(options.programs[1]);rejects([&]{snapshotShaders(changed);});
    auto largerDescriptor=descriptor;largerDescriptor["schemaVersion"]=2;largerDescriptor["maximumPrograms"]=1024;
    write(root/"larger.json",largerDescriptor.dump());
    auto larger=loadShaderReloadOptions(root/"larger.json");
    larger.programs.clear();
    for(unsigned i=0;i<1024;++i){auto program=options.programs[0];program.output="expanded-"+std::to_string(i)+".spv";larger.programs.push_back(program);}
    require(!snapshotShaders(larger).fingerprint.empty(),"Explicit version-two capacity must support its bounded catalog");
    larger.programs.push_back(options.programs[1]);rejects([&]{snapshotShaders(larger);});
    for(const auto& invalid:nlohmann::json::array({0,-1,1025,1.5,nullptr,"512"})){
        auto bad=largerDescriptor;bad["maximumPrograms"]=invalid;write(root/"invalid-capacity.json",bad.dump());
        rejects([&]{loadShaderReloadOptions(root/"invalid-capacity.json");});
    }
    // A partial edit keeps unchanged programs. A complete build must not
    // inherit stale outputs from a different build configuration.
    std::filesystem::create_directories(options.binaryRoot);
    write(options.binaryRoot / "previous.spv", "old configuration");
    auto full = largerDescriptor;
    full["completeCatalog"] = true;
    full["scratchRoot"] = "full";
    write(root / "full.json", full.dump());
    const auto clean = loadShaderReloadOptions(root / "full.json");
    const std::atomic<bool> running{false};
    const auto fresh = compileShaderCandidate(clean, snapshotShaders(clean), 1, running);
    require(fresh.passed && !std::filesystem::exists(fresh.candidate.directory / "previous.spv"),
        "Complete catalog must contain only declared outputs");
    require(snapshotShaders(clean).fingerprint != snapshotShaders(options).fingerprint,
        "Catalog inheritance policy must affect the shader fingerprint");
    full["completeCatalog"] = 1;
    write(root / "invalid-mode.json", full.dump());
    rejects([&]{ loadShaderReloadOptions(root / "invalid-mode.json"); });
    ShaderHotReloader service(options);service.requestRebuild();wait(service);require(service.status().state==ShaderReloadState::Ready,"Mixed GLSL/HLSL compilation failed");
    auto candidate=service.candidate();require(candidate.has_value(),"Complete mixed candidate missing");
    require(std::filesystem::exists(candidate->directory / "previous.spv"),
        "Legacy partial catalog must retain untouched programs");
    for(const auto name:{"probe.comp.spv","probe.hlsl.spv"}){require(read(candidate->directory/name).size()>20,"Real SPIR-V output missing");std::filesystem::copy_file(candidate->directory/name,root/"verified"/name);}
    service.finishCandidate(true,{});const auto active=service.status().activeGeneration;
    auto ordered=options;ordered.scratchRoot=root/"ordered";ordered.programs.clear();
    auto earlier=options.programs[1];earlier.defines={"VALUE=8u"};earlier.output="ordered.spv";
    auto later=options.programs[1];later.output="./ordered.spv";
    ordered.programs={earlier,later};const std::atomic<bool> notCancelled{false};
    const auto orderedResult=compileShaderCandidate(ordered,snapshotShaders(ordered),1,notCancelled);
    require(orderedResult.passed,"Repeated-output compilation failed");
    require(read(orderedResult.candidate.directory/"ordered.spv")==read(candidate->directory/"probe.hlsl.spv"),
        "Repeated outputs must preserve descriptor order");

    auto longOutput=options;longOutput.scratchRoot=root/"long-output";
    longOutput.programs[0].output=std::string(190,'g')+".spv";
    longOutput.programs[1].output=std::string(190,'h')+".spv";
    const auto longResult=compileShaderCandidate(longOutput,snapshotShaders(longOutput),1,notCancelled);
    require(longResult.passed,"Long GLSL and HLSL output paths must compile");
    require(read(longResult.candidate.directory/longOutput.programs[0].output)==read(candidate->directory/"probe.comp.spv"),
        "Long GLSL output differs from regular compilation");
    require(read(longResult.candidate.directory/longOutput.programs[1].output)==read(candidate->directory/"probe.hlsl.spv"),
        "Long HLSL output differs from regular compilation");
    write(root/"source/probe.hlsl","invalid shader syntax\n");service.requestRebuild();wait(service);
    require(service.status().state==ShaderReloadState::Error&&service.status().activeGeneration==active,"HLSL failure must preserve active generation");
    require(read(candidate->directory/"probe.hlsl.spv")==read(root/"verified/probe.hlsl.spv"),"Failed HLSL changed active bytes");
    write(root/"source/probe.hlsl",hlsl);service.requestRebuild();wait(service);require(service.status().state==ShaderReloadState::Ready,"Mixed compilation did not recover");service.finishCandidate(true,{});
    service.requestRebuild();service.cancel();wait(service);require(service.status().state==ShaderReloadState::Cancelled,"Mixed compilation cancellation failed");
    changed=options;changed.programs[1].compiler=root/"missing compiler.exe";ShaderHotReloader absent(changed);absent.requestRebuild();wait(absent);require(absent.status().state==ShaderReloadState::Error&&!absent.status().diagnostic.empty(),"Missing per-program compiler needs a diagnostic");
    auto projected=generated;projected.programs.clear();for(const auto& program:generated.programs)if(program.output=="projected_reflection_trace.comp.spv")projected.programs.push_back(program);
    require(projected.programs.size()==1&&!projected.programs[0].compiler.empty(),"Generated projected compiler descriptor missing");
    const auto expected=read(generated.binaryRoot/projected.programs[0].output);projected.binaryRoot=root/"empty";projected.scratchRoot=root/"projected";
    const std::atomic<bool> canceled{false};const auto actual=compileShaderCandidate(projected,snapshotShaders(projected),1,canceled);require(actual.passed,"Actual projected reload compilation failed");
    require(read(actual.candidate.directory/projected.programs[0].output)==expected,"Reload and normal-build projected SPIR-V differ");
    std::filesystem::copy_file(actual.candidate.directory/projected.programs[0].output,root/"verified/projected.spv");
    const nlohmann::json result={{"status","passed"},{"generatedPrograms",generated.programs.size()},{"programCapacity",512},{"mixedPrograms",2},{"projectedBytes",expected.size()},
        {"projectedBuildExact",true},{"hlslFailurePreservesActive",true},{"mixedRecovery",true},{"cancellation",true},{"missingCompilerRejected",true}};
    write(root/"result.json",result.dump(2)+"\n");std::cout<<result.dump()<<'\n';return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
