#include "ShaderCompileJob.hpp"
#include "platform/ProcessRunner.hpp"
#include <chrono>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <future>
#include <iomanip>
#include <limits>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>
namespace azurerender {
namespace {
bool validRelativeShaderPath(const std::filesystem::path& path){
    if(path.empty() || path.is_absolute())return false;
    for(const auto& part:path)if(part=="..")return false;
    return true;
}
std::string read(const std::filesystem::path& path,std::uint64_t limit){
    std::ifstream input(path,std::ios::binary|std::ios::ate);
    const auto length=input.tellg();
    if(length<0)throw std::runtime_error("Shader input unavailable: "+path.u8string());
    if(static_cast<std::uint64_t>(length)>limit)throw std::runtime_error("Shader input exceeds its byte budget");
    std::string value(static_cast<std::size_t>(length),'\0');
    input.seekg(0);
    if(!input.read(value.data(),static_cast<std::streamsize>(length))
        ||input.peek()!=std::char_traits<char>::eof()||input.bad())
        throw std::runtime_error("Shader input changed during read: "+path.u8string());
    return value;
}
std::string compilerOutputPath(const std::filesystem::path& path){
#ifdef _WIN32
    auto value=std::filesystem::absolute(path).lexically_normal().native();
    if(value.size()>=260 && value.rfind(L"\\\\?\\",0)!=0){
        value=value.rfind(L"\\\\",0)==0?L"\\\\?\\UNC\\"+value.substr(2):L"\\\\?\\"+value;
    }
    return std::filesystem::path(value).u8string();
#else
    return path.u8string();
#endif
}
}
ShaderSourceSnapshot snapshotShaders(const ShaderReloadOptions& options){
    if(options.maximumPrograms==0 || options.maximumPrograms>1024
        || options.programs.empty() || options.programs.size()>options.maximumPrograms || options.sourceBytes==0 || options.sourceBytes>16*1024*1024
        || options.timeoutMs==0 || options.timeoutMs>60000 || options.pollIntervalMs==0)
        throw std::invalid_argument("Invalid shader reload configuration");
    std::size_t metadataBytes=0;
    for(const auto& program:options.programs){
        if(program.arguments.size()>64||program.defines.size()>64||(program.outputOption!="-o"&&program.outputOption!="-Fo"))
            throw std::invalid_argument("Invalid shader compiler arguments or output option");
        for(const auto* values:{&program.arguments,&program.defines})for(const auto& value:*values){
            if(value.size()>4096||value.find('\0')!=std::string::npos)throw std::invalid_argument("Shader compiler argument exceeds bounds");
            metadataBytes+=value.size();
        }
        metadataBytes+=program.source.generic_u8string().size()+program.output.generic_u8string().size()+program.compiler.generic_u8string().size();
        if(metadataBytes>1024*1024)throw std::invalid_argument("Shader compiler metadata exceeds 1 MiB");
    }
    ShaderSourceSnapshot result;std::size_t bytes=0;
    for(const auto& entry:std::filesystem::recursive_directory_iterator(options.sourceRoot)){
        if(entry.is_symlink())throw std::invalid_argument("Shader snapshots require regular owned files");
        if(!entry.is_regular_file())continue;
        if(result.files.size()>=4096)throw std::invalid_argument("Shader source exceeds budget");
        if(entry.file_size()>options.sourceBytes-bytes)throw std::invalid_argument("Shader source exceeds budget");
        auto source=read(entry.path(),options.sourceBytes-bytes);
        bytes+=source.size();
        result.files.emplace(entry.path().lexically_relative(options.sourceRoot),std::move(source));
    }
    std::uint64_t hash=14695981039346656037ULL;
    auto append=[&](const std::string& text){for(const unsigned char c:text){hash^=c;hash*=1099511628211ULL;}hash^=0;hash*=1099511628211ULL;};
    if (options.completeCatalog) append("completeCatalog");
    for(const auto& [path,text]:result.files){append(path.generic_u8string());append(text);}
    for(const auto& program:options.programs){
        if(!validRelativeShaderPath(program.source) || !validRelativeShaderPath(program.output) || !result.files.count(program.source))
            throw std::invalid_argument("Shader program must reference a snapshot source and relative output");
        append(program.source.generic_u8string());append(program.output.generic_u8string());
        append((program.compiler.empty()?options.compiler:program.compiler).generic_u8string());append(program.outputOption);
        for(const auto& define:program.defines)append(define);
        for(const auto& argument:program.arguments)append(argument);
    }
    std::ostringstream fingerprint;fingerprint<<std::hex<<hash;result.fingerprint=fingerprint.str();return result;
}
ShaderCompileResult compileShaderCandidate(const ShaderReloadOptions& options,const ShaderSourceSnapshot& snapshot,
    std::uint64_t generation,const std::atomic<bool>& cancelled){
    ShaderCompileResult result;
    result.candidate={generation,options.scratchRoot/ std::to_string(generation)/"binary",snapshot.fingerprint};
    const auto sources=options.scratchRoot/std::to_string(generation)/"source";
    try{
        if(std::filesystem::exists(sources.parent_path()))throw std::runtime_error("Shader candidate generation already exists");
        std::filesystem::create_directories(result.candidate.directory);
        std::filesystem::create_directories(sources);
        for(const auto& [path,text]:snapshot.files){
            std::filesystem::create_directories((sources/path).parent_path());
            std::ofstream output(sources/path,std::ios::binary);output.write(text.data(),static_cast<std::streamsize>(text.size()));
            if(!output)throw std::runtime_error("Cannot persist shader snapshot");
        }
        if (!options.completeCatalog && std::filesystem::is_directory(options.binaryRoot)) {
            for (const auto& entry : std::filesystem::recursive_directory_iterator(options.binaryRoot)) {
                if (!entry.is_regular_file() || entry.path().extension() != ".spv") continue;
                const auto target = result.candidate.directory / entry.path().lexically_relative(options.binaryRoot);
                std::filesystem::create_directories(target.parent_path());
                std::filesystem::copy_file(entry.path(), target);
            }
        }
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(options.timeoutMs);
        // Compilers own separate processes and distinct outputs. Preserve the
        // declared order for aliases or non-ASCII output names, whose filesystem
        // case rules may differ from the portable catalog comparison.
        std::set<std::string> outputs;bool independent=true;
        for(const auto& program:options.programs){
            auto key=program.output.lexically_normal().generic_u8string();
            for(auto& c:key){const auto value=static_cast<unsigned char>(c);
                if(value>=128)independent=false;
                if(c>='A'&&c<='Z')c=static_cast<char>(c-'A'+'a');
            }
            if(!outputs.insert(key).second)independent=false;
        }
        std::atomic<std::size_t> next{0};std::atomic<bool> failed{false};
        std::mutex diagnosticMutex;std::string diagnostic;
        const auto compile=[&]{try{while(!failed){
            const auto index=next.fetch_add(1);
            if(index>=options.programs.size())return;
            const auto& program=options.programs[index];
            if(cancelled)throw std::runtime_error("Shader compilation cancelled");
            const auto remaining=std::chrono::duration_cast<std::chrono::milliseconds>(deadline-std::chrono::steady_clock::now()).count();
            if(remaining<=0)throw std::runtime_error("Shader compilation deadline exceeded");
            const auto target=result.candidate.directory/program.output;
            std::filesystem::create_directories(target.parent_path());
            ProcessRequest request;request.executable=program.compiler.empty()?options.compiler:program.compiler;request.workingDirectory=sources;
            request.timeoutMs=static_cast<std::uint32_t>(remaining);
            request.arguments=program.arguments;
            for(const auto& define:program.defines)request.arguments.push_back("-D"+define);
            request.arguments.insert(request.arguments.end(),{"-I",sources.u8string(),(sources/program.source).u8string(),program.outputOption,compilerOutputPath(target)});
            const auto process=runProcess(request,cancelled);
            if(!process.passed)throw std::runtime_error(process.diagnostic+"\n"+process.output);
            const auto code=read(target,std::numeric_limits<std::streamsize>::max());std::uint32_t magic=0;
            if(code.size()>=4)std::memcpy(&magic,code.data(),4);
            if(code.size()<20 || code.size()%4 || magic!=0x07230203)throw std::runtime_error("Compiler candidate is not SPIR-V");
        }}catch(const std::exception& error){
            std::lock_guard<std::mutex> lock(diagnosticMutex);
            if(diagnostic.empty())diagnostic=error.what();failed=true;
        }};
        const auto available=std::thread::hardware_concurrency();
        const auto limit=std::clamp<std::size_t>(available/2U,8,16);
        const auto workers=independent?std::min(limit,options.programs.size()):1;
        std::vector<std::future<void>> jobs;jobs.reserve(workers);
        for(std::size_t i=0;i<workers;++i)jobs.push_back(std::async(std::launch::async,compile));
        for(auto& job:jobs)job.get();
        result.cancelled=cancelled;
        if(failed)throw std::runtime_error(diagnostic);
        result.passed=true;
    }catch(const std::exception& error){result.diagnostic=std::string(error.what()).substr(0,65536);}
    return result;
}
}
