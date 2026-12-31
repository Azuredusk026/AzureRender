#include "render/reload/ShaderInputs.hpp"

#include <shaderc/shaderc.h>
#include <spirv-tools/libspirv.h>

#include <charconv>
#include <cstring>
#include <memory>
#include <sstream>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#else
#include <dlfcn.h>
#endif

namespace azurerender::reload {
namespace {
template<class T, class Release> auto own(T* handle, Release release) {
    return std::unique_ptr<T, Release>(handle, release);
}

// Development SDK libraries are loaded only when the first edit needs them.
// The input catalog never supplies a command or a library search directory.
class Library final {
public:
    explicit Library(const char* stem) {
#ifdef _WIN32
        const auto path = fs::u8path(AZURE_RELOAD_SDK_BIN) / (std::string(stem) + ".dll");
        handle_ = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
#else
        handle_ = dlopen(("lib" + std::string(stem) + ".so").c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
        if (!handle_) throw std::runtime_error(std::string("Vulkan SDK library unavailable: ") + stem);
    }
    Library(const Library&) = delete;
    ~Library() {
#ifdef _WIN32
        FreeLibrary(handle_);
#else
        dlclose(handle_);
#endif
    }
    template<class T> T function(const char* name) const {
#ifdef _WIN32
        const auto address = GetProcAddress(handle_, name);
#else
        const auto address = dlsym(handle_, name);
#endif
        if (!address) throw std::runtime_error(std::string("Missing Vulkan SDK entry point: ") + name);
        T pointer{};
        static_assert(sizeof(pointer) == sizeof(address));
        std::memcpy(&pointer, &address, sizeof(pointer));
        return pointer;
    }
private:
#ifdef _WIN32
    HMODULE handle_{};
#else
    void* handle_{};
#endif
};

struct Sdk {
    Library compiler{"shaderc_shared"}, validator{"SPIRV-Tools-shared"};
#define AZURE_SDK_ENTRY(lib, name) decltype(&::name) name = lib.function<decltype(&::name)>(#name)
    AZURE_SDK_ENTRY(compiler, shaderc_compiler_initialize);
    AZURE_SDK_ENTRY(compiler, shaderc_compiler_release);
    AZURE_SDK_ENTRY(compiler, shaderc_compile_options_initialize);
    AZURE_SDK_ENTRY(compiler, shaderc_compile_options_release);
    AZURE_SDK_ENTRY(compiler, shaderc_compile_options_add_macro_definition);
    AZURE_SDK_ENTRY(compiler, shaderc_compile_options_set_include_callbacks);
    AZURE_SDK_ENTRY(compiler, shaderc_compile_options_set_target_env);
    AZURE_SDK_ENTRY(compiler, shaderc_compile_into_spv);
    AZURE_SDK_ENTRY(compiler, shaderc_result_release);
    AZURE_SDK_ENTRY(compiler, shaderc_result_get_compilation_status);
    AZURE_SDK_ENTRY(compiler, shaderc_result_get_error_message);
    AZURE_SDK_ENTRY(compiler, shaderc_result_get_length);
    AZURE_SDK_ENTRY(compiler, shaderc_result_get_bytes);
    AZURE_SDK_ENTRY(validator, spvContextCreate);
    AZURE_SDK_ENTRY(validator, spvContextDestroy);
    AZURE_SDK_ENTRY(validator, spvValidateBinary);
    AZURE_SDK_ENTRY(validator, spvDiagnosticDestroy);
#undef AZURE_SDK_ENTRY
};

struct Includes {
    const fs::path& root;
    const Files& files;
    struct Result { shaderc_include_result info{}; std::string path; };
    shaderc_include_result failure{"", 0, "Cannot resolve include", 22, nullptr};

    static shaderc_include_result* resolve(void* user, const char* name, int kind,
                                            const char* parent, std::size_t depth) noexcept {
        auto& inputs = *static_cast<Includes*>(user);
        try {
            if (depth > 64) return &inputs.failure;
            const auto path = includePath(inputs.root, fs::u8path(parent), name,
                                           kind == shaderc_include_type_relative, &inputs.files);
            const auto match = inputs.files.find(path);
            if (match == inputs.files.end() || !match->second) return &inputs.failure;
            auto result = std::make_unique<Result>();
            result->path = path.u8string();
            const auto& content = *match->second;
            result->info = {result->path.c_str(), result->path.size(), content.data(), content.size(), result.get()};
            return &result.release()->info;
        } catch (...) { return &inputs.failure; }
    }
    static void release(void*, shaderc_include_result* result) noexcept {
        if (result) delete static_cast<Result*>(result->user_data);
    }
};

Problem compilerProblem(const fs::path& fallback, const std::string& log) {
    std::istringstream lines(log);
    for (std::string line; std::getline(lines, line);) {
        if (line.find("error") == std::string::npos) continue;
        for (auto i = line.find(':'); i != std::string::npos; i = line.find(':', i + 1)) {
            unsigned number = 0;
            const auto end = line.data() + line.size();
            const auto parsed = std::from_chars(line.data() + i + 1, end, number);
            if (parsed.ec != std::errc{} || parsed.ptr == end || *parsed.ptr != ':' || !number) continue;
            return Problem(fs::u8path(line.substr(0, i)), number, "ShaderSyntax", log);
        }
    }
    return Problem(fallback, 1, "ShaderSyntax", log.empty() ? "GLSL compilation failed" : log);
}

shaderc_shader_kind stage(const Program& program) {
    auto ext = program.source.extension();
    if (ext == ".glsl") ext = fs::u8path(program.output).stem().extension();
    if (ext == ".vert") return shaderc_vertex_shader;
    if (ext == ".frag") return shaderc_fragment_shader;
    if (ext == ".comp") return shaderc_compute_shader;
    return shaderc_glsl_infer_from_source;
}
} // namespace

std::vector<char> compile(const Program& program, const fs::path& root, const Files& files) {
    const auto& source = files.at(program.source);
    if (!source) throw Problem(program.source, 1, "MissingSource", "Cannot read GLSL source");
    static const Sdk sdk;
    auto compiler = own(sdk.shaderc_compiler_initialize(), sdk.shaderc_compiler_release);
    auto options = own(sdk.shaderc_compile_options_initialize(), sdk.shaderc_compile_options_release);
    if (!compiler || !options) throw std::runtime_error("Cannot initialize shaderc");
    Includes inputs{root, files};
    sdk.shaderc_compile_options_set_include_callbacks(options.get(), Includes::resolve, Includes::release, &inputs);
    const auto version = program.vulkan == 13 ? shaderc_env_version_vulkan_1_3 :
                         program.vulkan == 11 ? shaderc_env_version_vulkan_1_1 : shaderc_env_version_vulkan_1_0;
    sdk.shaderc_compile_options_set_target_env(options.get(), shaderc_target_env_vulkan, version);
    for (const auto& define : program.defines) {
        const auto equals = define.find('=');
        const auto name = define.substr(0, equals);
        const auto value = equals == std::string::npos ? "1" : define.substr(equals + 1);
        sdk.shaderc_compile_options_add_macro_definition(options.get(), name.data(), name.size(), value.data(), value.size());
    }
    const auto path = program.source.u8string();
    auto result = own(sdk.shaderc_compile_into_spv(compiler.get(), source->data(), source->size(),
                           stage(program), path.c_str(), "main", options.get()), sdk.shaderc_result_release);
    if (!result) throw std::runtime_error("shaderc returned an empty compilation");
    if (sdk.shaderc_result_get_compilation_status(result.get()) != shaderc_compilation_status_success)
        throw compilerProblem(program.source, sdk.shaderc_result_get_error_message(result.get()));
    const auto length = sdk.shaderc_result_get_length(result.get());
    if (length < 20 || length % 4 || length > 16 * 1024 * 1024)
        throw Problem(program.source, 1, "ShaderBinary", "Invalid SPIR-V size");
    const auto* bytes = sdk.shaderc_result_get_bytes(result.get());
    std::vector<std::uint32_t> words(length / 4);
    std::memcpy(words.data(), bytes, length);
    const auto target = program.vulkan == 13 ? SPV_ENV_VULKAN_1_3 :
                        program.vulkan == 11 ? SPV_ENV_VULKAN_1_1 : SPV_ENV_VULKAN_1_0;
    auto context = own(sdk.spvContextCreate(target), sdk.spvContextDestroy);
    if (!context) throw std::runtime_error("Cannot initialize SPIR-V validation");
    spv_diagnostic issue = nullptr;
    const auto status = sdk.spvValidateBinary(context.get(), words.data(), words.size(), &issue);
    auto diagnostic = own(issue, sdk.spvDiagnosticDestroy);
    if (status != SPV_SUCCESS)
        throw Problem(program.source, 1, "ShaderBinary", issue && issue->error ? issue->error : "Invalid SPIR-V");
    return {bytes, bytes + length};
}
} // namespace azurerender::reload
