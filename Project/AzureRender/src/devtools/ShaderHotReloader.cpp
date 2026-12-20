#include "ShaderHotReloader.hpp"
#include "ShaderCompileJob.hpp"
#include <chrono>
#include <future>
#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <thread>
#include <algorithm>
namespace azurerender {

ShaderReloadOptions loadShaderReloadOptions(const std::filesystem::path& path) {
    if (std::filesystem::file_size(path) > 1024 * 1024)
        throw std::invalid_argument("Shader reload descriptor exceeds budget");
    std::ifstream input(path);
    const auto data = nlohmann::json::parse(input);
    const auto& version = data.at("schemaVersion");
    if (version != 1 && version != 2) throw std::invalid_argument("Unsupported shader reload descriptor");

    const auto resolve = [&](const std::string& value) {
        return std::filesystem::absolute(path.parent_path() / std::filesystem::u8path(value));
    };
    ShaderReloadOptions options;
    options.sourceRoot = resolve(data.at("sourceRoot").get<std::string>());
    options.binaryRoot = resolve(data.at("binaryRoot").get<std::string>());
    options.scratchRoot = resolve(data.at("scratchRoot").get<std::string>());
    options.compiler = resolve(data.at("compiler").get<std::string>());
    options.pollIntervalMs = data.value("pollIntervalMs", options.pollIntervalMs);
    options.timeoutMs = data.value("timeoutMs", options.timeoutMs);
    options.sourceBytes = data.value("sourceBytes", options.sourceBytes);
    if (version == 2) {
        const auto& limit = data.at("maximumPrograms");
        if (!limit.is_number_integer() || limit < 1 || limit > 1024)
            throw std::invalid_argument("Shader maximumPrograms must be an integer within one through 1024");
        options.maximumPrograms = limit.get<std::size_t>();
        if (data.contains("completeCatalog") && !data.at("completeCatalog").is_boolean())
            throw std::invalid_argument("Shader completeCatalog must be a boolean");
        options.completeCatalog = data.value("completeCatalog", false);
    }

    for (const auto& program : data.at("programs")) {
        ShaderProgramDescriptor description;
        description.source = std::filesystem::u8path(program.at("source").get<std::string>());
        description.output = std::filesystem::u8path(program.at("output").get<std::string>());
        description.defines = program.value("defines", std::vector<std::string>{});
        description.arguments = program.value("arguments", std::vector<std::string>{});
        description.outputOption = program.value("outputOption", description.outputOption);
        const auto compiler = program.value("compiler", std::string{});
        if (!compiler.empty()) description.compiler = resolve(compiler);
        options.programs.push_back(std::move(description));
    }
    return options;
}

struct ShaderHotReloader::State {
    ShaderReloadOptions options;
    ShaderReloadStatus status;
    std::optional<ShaderReloadCandidate> candidate, active;
    std::future<ShaderCompileResult> job;
    std::future<ShaderSourceSnapshot> scan;
    bool supersededScan = false;
    std::atomic<bool> cancelled{false};
    std::uint64_t lastGeneration = 0;
    std::string observed;
    std::chrono::steady_clock::time_point lastPoll{};
    std::thread::id owner = std::this_thread::get_id();
    std::vector<std::filesystem::path> retired;
    void check() const {
        if (owner != std::this_thread::get_id()) throw std::logic_error("Shader reload requires its owner thread");
    }
    void discard(const ShaderReloadCandidate& value) {
        if (value.directory.empty()) return;
        const auto target = options.scratchRoot / std::to_string(value.generation);
        if (value.directory != target / "binary")
            throw std::logic_error("Shader candidate retirement leaves its reserved generation");
        std::error_code error;
        std::filesystem::remove_all(target, error);
        if (error) {
            retired.push_back(target);
            status.diagnostic = "Shader retirement deferred: " + error.message();
        }
    }
    void compile(ShaderSourceSnapshot snapshot) {
        reap();
        if (retired.size() >= 4) throw std::runtime_error("Shader retirement budget awaits file release");
        observed = snapshot.fingerprint;
        cancelled = false;
        if (lastGeneration == UINT64_MAX) throw std::overflow_error("No free shader generation");
        const auto generation = lastGeneration + 1;
        job = std::async(std::launch::async, [this, snapshot = std::move(snapshot), generation] {
            return compileShaderCandidate(options, snapshot, generation, cancelled);
        });
        status.state = ShaderReloadState::Compiling;
        status.diagnostic.clear();
    }

    void collectCompilation() {
        if (job.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) return;
        auto result = job.get();
        if (!result.candidate.directory.empty()) lastGeneration = result.candidate.generation;
        status.diagnostic = std::move(result.diagnostic);
        if (cancelled || result.cancelled) {
            status.state = ShaderReloadState::Cancelled;
        } else if (!result.passed) {
            status.state = ShaderReloadState::Error;
        } else {
            candidate = std::move(result.candidate);
            status.state = ShaderReloadState::Ready;
            return;
        }
        discard(result.candidate);
    }

    void reap() {
        retired.erase(std::remove_if(retired.begin(), retired.end(),
                                     [](const auto& path) {
                                         std::error_code error;
                                         std::filesystem::remove_all(path, error);
                                         return !error;
                                     }),
                      retired.end());
    }
};

ShaderHotReloader::ShaderHotReloader(ShaderReloadOptions options) : state_(std::make_unique<State>()) {
    state_->options = std::move(options);
    state_->options.sourceRoot = std::filesystem::absolute(state_->options.sourceRoot);
    state_->options.binaryRoot = std::filesystem::absolute(state_->options.binaryRoot);
    state_->options.scratchRoot = std::filesystem::absolute(state_->options.scratchRoot);
    try {
        state_->observed = snapshotShaders(state_->options).fingerprint;
    } catch (const std::exception& error) {
        state_->status.state = ShaderReloadState::Error;
        state_->status.diagnostic = error.what();
    }
}

ShaderHotReloader::~ShaderHotReloader() {
    state_->cancelled = true;
    try {
        if (state_->job.valid()) state_->discard(state_->job.get().candidate);
        if (state_->candidate) state_->discard(*state_->candidate);
        if (state_->active) state_->discard(*state_->active);
        state_->reap();
    } catch (...) {
    }
}

void ShaderHotReloader::requestRebuild() {
    auto& state = *state_;
    state.check();
    if (state.status.state == ShaderReloadState::Compiling || state.status.state == ShaderReloadState::Ready)
        return;
    try {
        state.supersededScan = state.scan.valid();
        state.compile(snapshotShaders(state.options));
    } catch (const std::exception& error) {
        state.status.state = ShaderReloadState::Error;
        state.status.diagnostic = error.what();
    }
}

void ShaderHotReloader::poll() {
    auto& state = *state_;
    state.check();
    if (state.status.state == ShaderReloadState::Compiling) {
        state.collectCompilation();
        return;
    }
    if (state.status.state == ShaderReloadState::Ready) return;
    try {
        if (state.scan.valid()) {
            if (state.scan.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) return;
            if (state.supersededScan) {
                // An explicit rebuild captured newer input while the previous scan was running.
                state.scan = {};
                state.supersededScan = false;
            } else {
                auto snapshot = state.scan.get();
                if (snapshot.fingerprint != state.observed) {
                    state.compile(std::move(snapshot));
                    return;
                }
            }
        }
        const auto now = std::chrono::steady_clock::now();
        if (now - state.lastPoll < std::chrono::milliseconds(state.options.pollIntervalMs)) return;
        state.lastPoll = now;
        state.scan = std::async(std::launch::async, [&state] { return snapshotShaders(state.options); });
    } catch (const std::exception& error) {
        state.status.state = ShaderReloadState::Error;
        state.status.diagnostic = error.what();
    }
}

ShaderReloadStatus ShaderHotReloader::status() const {
    state_->check();
    return state_->status;
}

std::optional<ShaderReloadCandidate> ShaderHotReloader::candidate() const {
    state_->check();
    return state_->candidate;
}

void ShaderHotReloader::finishCandidate(bool accepted, std::string diagnostic) {
    auto& state = *state_;
    state.check();
    if (!state.candidate || state.status.state != ShaderReloadState::Ready)
        throw std::logic_error("No complete shader candidate");
    state.status.diagnostic = std::move(diagnostic);
    if (accepted) {
        if (state.active) state.discard(*state.active);
        state.active = std::move(state.candidate);
        state.status.activeGeneration = state.active->generation;
    } else
        state.discard(*state.candidate);
    state.candidate.reset();
    state.status.state = accepted ? ShaderReloadState::Idle : ShaderReloadState::Error;
}

void ShaderHotReloader::cancel() {
    state_->check();
    state_->cancelled = true;
    if (state_->candidate) {
        state_->discard(*state_->candidate);
        state_->candidate.reset();
    }
    if (state_->status.state != ShaderReloadState::Compiling) state_->status.state = ShaderReloadState::Cancelled;
}
} // namespace azurerender
