#include "ShaderCompileJob.hpp"
#include "platform/ProcessRunner.hpp"
#include <chrono>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <future>
#include <iomanip>
#include <limits>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>
namespace azurerender {
namespace {
bool validRelativeShaderPath(const std::filesystem::path& path) {
    if (path.empty() || path.has_root_path()) return false;
    for (const auto& part : path)
        if (part == "..") return false;
    return true;
}
std::string read(const std::filesystem::path& path, std::uint64_t limit) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto length = input.tellg();
    if (length < 0) throw std::runtime_error("Shader input unavailable: " + path.u8string());
    if (static_cast<std::uint64_t>(length) > limit)
        throw std::runtime_error("Shader input exceeds its byte budget");
    std::string value(static_cast<std::size_t>(length), '\0');
    input.seekg(0);
    if (!input.read(value.data(), static_cast<std::streamsize>(length)) ||
        input.peek() != std::char_traits<char>::eof() || input.bad())
        throw std::runtime_error("Shader input changed during read: " + path.u8string());
    return value;
}
std::string compilerOutputPath(const std::filesystem::path& path) {
#ifdef _WIN32
    auto value = std::filesystem::absolute(path).lexically_normal().native();
    if (value.size() >= 260 && value.rfind(L"\\\\?\\", 0) != 0) {
        value = value.rfind(L"\\\\", 0) == 0 ? L"\\\\?\\UNC\\" + value.substr(2) : L"\\\\?\\" + value;
    }
    return std::filesystem::path(value).u8string();
#else
    return path.u8string();
#endif
}

ShaderReloadCandidate reserveCandidate(const ShaderReloadOptions& options, std::uint64_t generation,
                                       const std::string& fingerprint, const std::atomic<bool>& cancelled) {
    const auto& root = options.scratchRoot;
    std::filesystem::create_directories(root);
    // A recursive snapshot or a partial binary copy must never see its own output.
    const bool copyBinaries = !options.completeCatalog && std::filesystem::is_directory(options.binaryRoot);
    for (auto path = std::filesystem::canonical(root);; path = path.parent_path()) {
        if (std::filesystem::equivalent(path, options.sourceRoot) ||
            (copyBinaries && std::filesystem::equivalent(path, options.binaryRoot)))
            throw std::invalid_argument("Shader scratch directory lies within a reload input tree");
        if (path == path.root_path()) break;
    }
    for (;;) {
        if (cancelled) throw std::runtime_error("Shader compilation cancelled");
        const auto directory = root / std::to_string(generation);
        ShaderReloadCandidate candidate{generation, directory / "binary", fingerprint};
        // Directory creation decides ownership, even across editor processes.
        if (std::filesystem::create_directory(directory)) return candidate;
        if (generation == UINT64_MAX) throw std::overflow_error("No free shader generation");
        ++generation;
    }
}

// Preserve declaration order for aliases and for non-ASCII output names whose
// case folding depends on the filesystem. Independent compilers run in parallel.
std::size_t compilerCount(const std::vector<ShaderProgramDescriptor>& programs) {
    std::set<std::string> outputs;
    for (const auto& program : programs) {
        auto key = program.output.lexically_normal().generic_u8string();
        for (auto& c : key) {
            if (static_cast<unsigned char>(c) >= 128) return 1;
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        }
        if (!outputs.insert(key).second) return 1;
    }
    const auto limit = std::clamp<std::size_t>(std::thread::hardware_concurrency() / 2U, 8, 16);
    return std::min(limit, programs.size());
}

void compileProgram(const ShaderReloadOptions& options, const ShaderProgramDescriptor& program,
                    const std::filesystem::path& directory, std::chrono::steady_clock::time_point deadline,
                    const std::atomic<bool>& cancelled) {
    if (cancelled) throw std::runtime_error("Shader compilation cancelled");
    const auto remaining =
        std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
    if (remaining <= 0) throw std::runtime_error("Shader compilation deadline exceeded");

    const auto target = directory / program.output;
    const auto sources = directory.parent_path() / "source";
    std::filesystem::create_directories(target.parent_path());
    ProcessRequest request;
    request.executable = program.compiler.empty() ? options.compiler : program.compiler;
    request.workingDirectory = sources;
    request.timeoutMs = static_cast<std::uint32_t>(remaining);
    request.arguments = program.arguments;
    for (const auto& define : program.defines)
        request.arguments.push_back("-D" + define);
    request.arguments.insert(request.arguments.end(),
                             {"-I", sources.u8string(), (sources / program.source).u8string(),
                              program.outputOption, compilerOutputPath(target)});
    const auto process = runProcess(request, cancelled);
    if (!process.passed) throw std::runtime_error(process.diagnostic + "\n" + process.output);

    const auto code = read(target, std::numeric_limits<std::streamsize>::max());
    std::uint32_t magic = 0;
    if (code.size() >= sizeof(magic)) std::memcpy(&magic, code.data(), sizeof(magic));
    if (code.size() < 20 || code.size() % 4 || magic != 0x07230203)
        throw std::runtime_error("Compiler candidate is not SPIR-V");
}

void compilePrograms(const ShaderReloadOptions& options, const std::filesystem::path& directory,
                     const std::atomic<bool>& cancelled) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(options.timeoutMs);
    std::atomic<std::size_t> next{0};
    std::atomic<bool> failed{false};
    std::string diagnostic;
    const auto compile = [&] {
        try {
            while (!failed) {
                const auto index = next.fetch_add(1);
                if (index >= options.programs.size()) return;
                compileProgram(options, options.programs[index], directory, deadline, cancelled);
            }
        } catch (const std::exception& error) {
            // Only the first failing worker writes. The owner reads after every join.
            if (!failed.exchange(true)) diagnostic = error.what();
        }
    };

    const auto workers = compilerCount(options.programs);
    std::vector<std::future<void>> jobs;
    jobs.reserve(workers);
    for (std::size_t i = 0; i < workers; ++i)
        jobs.push_back(std::async(std::launch::async, compile));
    for (auto& job : jobs)
        job.get();
    if (failed) throw std::runtime_error(diagnostic);
}

} // namespace
ShaderSourceSnapshot snapshotShaders(const ShaderReloadOptions& options) {
    if (options.maximumPrograms == 0 || options.maximumPrograms > 1024 || options.programs.empty() ||
        options.programs.size() > options.maximumPrograms || options.sourceBytes == 0 ||
        options.sourceBytes > 16 * 1024 * 1024 || options.timeoutMs == 0 || options.timeoutMs > 60000 ||
        options.pollIntervalMs == 0)
        throw std::invalid_argument("Invalid shader reload configuration");
    std::size_t metadataBytes = 0;
    for (const auto& program : options.programs) {
        if (program.arguments.size() > 64 || program.defines.size() > 64 ||
            (program.outputOption != "-o" && program.outputOption != "-Fo"))
            throw std::invalid_argument("Invalid shader compiler arguments or output option");
        for (const auto* values : {&program.arguments, &program.defines})
            for (const auto& value : *values) {
                if (value.size() > 4096 || value.find('\0') != std::string::npos)
                    throw std::invalid_argument("Shader compiler argument exceeds bounds");
                metadataBytes += value.size();
            }
        metadataBytes += program.source.generic_u8string().size() + program.output.generic_u8string().size() +
                         program.compiler.generic_u8string().size();
        if (metadataBytes > 1024 * 1024) throw std::invalid_argument("Shader compiler metadata exceeds 1 MiB");
    }
    ShaderSourceSnapshot result;
    std::size_t bytes = 0;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(options.sourceRoot)) {
        if (entry.is_symlink()) throw std::invalid_argument("Shader snapshots require regular owned files");
        if (!entry.is_regular_file()) continue;
        if (result.files.size() >= 4096) throw std::invalid_argument("Shader source exceeds budget");
        if (entry.file_size() > options.sourceBytes - bytes)
            throw std::invalid_argument("Shader source exceeds budget");
        auto source = read(entry.path(), options.sourceBytes - bytes);
        bytes += source.size();
        result.files.emplace(entry.path().lexically_relative(options.sourceRoot), std::move(source));
    }
    std::uint64_t hash = 14695981039346656037ULL;
    auto append = [&](const std::string& text) {
        for (const unsigned char c : text) {
            hash ^= c;
            hash *= 1099511628211ULL;
        }
        hash ^= 0;
        hash *= 1099511628211ULL;
    };
    if (options.completeCatalog) append("completeCatalog");
    for (const auto& [path, text] : result.files) {
        append(path.generic_u8string());
        append(text);
    }
    for (const auto& program : options.programs) {
        if (!validRelativeShaderPath(program.source) || !validRelativeShaderPath(program.output) ||
            !result.files.count(program.source))
            throw std::invalid_argument("Shader program must reference a snapshot source and relative output");
        append(program.source.generic_u8string());
        append(program.output.generic_u8string());
        append((program.compiler.empty() ? options.compiler : program.compiler).generic_u8string());
        append(program.outputOption);
        for (const auto& define : program.defines)
            append(define);
        for (const auto& argument : program.arguments)
            append(argument);
    }
    std::ostringstream fingerprint;
    fingerprint << std::hex << hash;
    result.fingerprint = fingerprint.str();
    return result;
}

ShaderCompileResult compileShaderCandidate(const ShaderReloadOptions& options,
                                           const ShaderSourceSnapshot& snapshot, std::uint64_t generation,
                                           const std::atomic<bool>& cancelled) {
    ShaderCompileResult result;
    try {
        result.candidate = reserveCandidate(options, generation, snapshot.fingerprint, cancelled);
        const auto sources = result.candidate.directory.parent_path() / "source";
        std::filesystem::create_directory(result.candidate.directory);
        std::filesystem::create_directory(sources);
        for (const auto& [path, text] : snapshot.files) {
            std::filesystem::create_directories((sources / path).parent_path());
            std::ofstream output(sources / path, std::ios::binary);
            output.write(text.data(), static_cast<std::streamsize>(text.size()));
            if (!output) throw std::runtime_error("Cannot persist shader snapshot");
        }
        if (!options.completeCatalog && std::filesystem::is_directory(options.binaryRoot)) {
            for (const auto& entry : std::filesystem::recursive_directory_iterator(options.binaryRoot)) {
                if (!entry.is_regular_file() || entry.path().extension() != ".spv") continue;
                const auto target =
                    result.candidate.directory / entry.path().lexically_relative(options.binaryRoot);
                std::filesystem::create_directories(target.parent_path());
                std::filesystem::copy_file(entry.path(), target);
            }
        }
        compilePrograms(options, result.candidate.directory, cancelled);
        result.cancelled = cancelled;
        result.passed = true;
    } catch (const std::exception& error) {
        result.cancelled = cancelled;
        result.diagnostic = std::string(error.what()).substr(0, 65536);
    }
    return result;
}
} // namespace azurerender
