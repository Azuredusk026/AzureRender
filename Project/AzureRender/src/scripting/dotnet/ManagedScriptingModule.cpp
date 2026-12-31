#include "scripting/dotnet/ManagedScriptingModule.hpp"
#include "scripting/dotnet/ManagedScriptRuntime.hpp"
#include "scripting/dotnet/ManagedBuildDiagnostics.hpp"
#include "scripting/dotnet/ManagedModule.hpp"
#include "assets/DebouncedChanges.hpp"
#include "resources/ResourceLocator.hpp"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <future>
#include <thread>
#include <utility>

namespace azurerender {
void registerManagedScripting(ScriptRuntimeRegistry& registry) {
    for (const auto* backend : {"coreclr", "nativeaot"})
        registry.add(backend, 1, [](auto& runtime, auto& game, auto& assets, const auto& config) {
            return std::make_unique<ManagedScriptRuntime>(runtime, game, assets, config);
        });
}

ManagedBuildOptions ManagedBuildOptions::development() {
    ManagedBuildOptions options;
    const auto* flag = std::getenv("AZURERENDER_CSHARP_AUTOBUILD");
    if (!flag || !*flag || std::string_view(flag) == "0") return options;
    options.enabled = true;
    options.compiler = std::string_view(flag) == "1"
        ? ResourceLocator::executableDirectory() / "managed/compiler/Azure.ScriptCompiler.dll"
        : std::filesystem::u8path(flag);
    return options;
}

namespace managed_build {
using Clock = std::chrono::steady_clock;
static std::atomic<std::uint64_t> nextSession{0};

// Only immutable paths and JSON cross into a worker. The Roslyn session holds
// syntax trees and an unpublished assembly. No script callback ABI is exposed.
struct Compiler {
    std::filesystem::path module, runtime;
    Json config;

    Json call(const char* operation, std::uint64_t revision = 0) const {
        auto request = config;
        request["operation"] = operation;
        request["revision"] = revision;
        ManagedModule extension("coreclr", module, runtime, ManagedModule::EntryPoint::DevelopmentCompiler);
        return extension.call({}, request);
    }
};
} // namespace managed_build

struct ManagedBuildCoordinator::State {
    using Clock = managed_build::Clock;
    using Json = managed_build::Json;
    AssetDatabase& assets;
    const ManagedBuildOptions options;
    ManagedBuildHost host;
    const std::thread::id owner = std::this_thread::get_id();
    managed_build::Compiler compiler;
    managed_build::BuildProblems problems;
    Status status;
    DebouncedChanges<std::uint64_t> changes;
    Clock::time_point next{};
    bool polling = false, discardJob = false, started = false;
    std::future<Json> job;

    State(AssetDatabase& db, ManagedBuildOptions settings, ManagedBuildHost callbacks)
        : assets(db), options(std::move(settings)), host(std::move(callbacks)), changes(options.debounce) {
        const auto& project = assets.project();
        const auto& config = project.scriptingConfiguration;
        if (config.at("backend") != "coreclr" || !host.access || !options.compiler.is_absolute() ||
            options.scanInterval.count() <= 0)
            throw std::invalid_argument("Auto-build requires CoreCLR, a host access policy, an absolute compiler path and a positive interval");
        compiler.module = options.compiler;
        compiler.runtime = db.resolveReference(config.at("runtimeConfig").get<std::string>());
        compiler.config = {{"session", ++managed_build::nextSession},
                           {"root", project.file.parent_path().u8string()},
                           {"assets", project.mounts.at("assets").u8string()},
                           {"engine", db.resolveReference(config.at("module").get<std::string>()).u8string()}};
        status.enabled = options.enabled;
    }

    ~State() {
        if (job.valid()) job.wait();
        if (started) try { compiler.call("close"); } catch (...) {}
    }

    void checkOwner() const {
        if (owner != std::this_thread::get_id()) throw std::logic_error("Managed build owner thread required");
    }

    void reject(const Json& errors) {
        const auto& project = assets.project();
        if (!problems.replace(errors, project.mounts.at("assets"), project.file, host)) return;
        ++status.rejected;
        // An externally created file can fail its very first build. Reveal
        // still needs an asset identity even though no manifest was published.
        for (const auto& issue : problems.entries) {
            if (issue.asset.empty()) continue;
            const auto& records = assets.records();
            if (std::any_of(records.begin(), records.end(), [&](const auto& item) {
                    return item.second.virtualPath == issue.asset;
                })) continue;
            std::error_code ec;
            if (!std::filesystem::is_regular_file(std::filesystem::u8path(issue.path), ec)) continue;
            try { assets.refresh(); }
            catch (const std::exception& error) { RuntimeDiagnostics::instance().warning("script.index", error.what()); }
            break;
        }
    }

    void discard() {
        ++status.discarded;
        status.staged = false;
        changes.rearm();
        next = {};
    }

    void pause() {
        status.paused = true;
        if (job.valid()) discardJob = true;
        if (status.staged) discard();
        next = {};
    }

    void scan() {
        job = std::async(std::launch::async, [target = compiler] {
            auto failures = managed_build::buildErrors(target.module);
            if (!failures.empty()) return Json{{"bootstrap", std::move(failures)}};
            return target.call("scan");
        });
        // The worker may create its session even when the first scan is
        // discarded by a Play transition or an immediate document close.
        started = true;
    }

    void compile() {
        job = std::async(std::launch::async, [target = compiler, revision = changes.observed()] {
            return target.call("compile", revision);
        });
        ++status.builds;
        status.compiling = true;
    }

    void receive() {
        const bool compiling = std::exchange(status.compiling, false);
        if (std::exchange(discardJob, false)) {
            try { job.get(); } catch (...) {}
            if (compiling) discard();
            return;
        }
        auto result = job.get();
        next = Clock::now() + options.scanInterval;
        if (result.contains("bootstrap")) {
            reject(result.at("bootstrap"));
            return;
        }
        const auto revision = result.at("revision").get<std::uint64_t>();
        status.sources = result.at("count").get<std::size_t>();
        if (compiling) {
            if (revision != changes.observed()) return discard();
            status.compileMs = result.at("milliseconds").get<double>();
            status.parsed = result.at("parsed").get<std::size_t>();
            if (!result.at("errors").empty()) return reject(result.at("errors"));
            status.staged = true;
            return;
        }
        if (!status.ready) {
            status.ready = true;
            if (!options.buildOnStart || status.sources == 0) changes.baseline(revision);
        }
        if (changes.observe(revision)) compile();
    }

    bool publish() {
        // The access check and commit are on the host thread. No completion
        // callback on a worker may write into a preview or a running export.
        const auto result = compiler.call("publish", changes.observed());
        if (result.at("stale").get<bool>()) {
            discard();
            return false;
        }
        const auto created = result.at("created").get<std::size_t>();
        if (created) {
            try {
                auto indexed = assets;
                indexed.refresh();
                compiler.call("accept");
                assets = std::move(indexed);
            } catch (...) {
                compiler.call("rollback");
                throw;
            }
        }
        status.staged = false;
        ++status.published;
        status.behaviours = result.at("behaviours").get<std::size_t>();
        status.newManifests = created;
        problems.clear();
        if (host.reload) host.reload();
        return true;
    }

    bool poll() {
        checkOwner();
        if (polling) {
            ++status.reentries;
            return false;
        }
        polling = true;
        struct Guard { bool& value; ~Guard() { value = false; } } guard{polling};
        try {
            if (!status.enabled || !host.access().writable()) {
                pause();
                return false;
            }
            status.paused = false;
            if (job.valid()) {
                if (job.wait_for(std::chrono::seconds(0)) == std::future_status::ready) receive();
            } else if (status.staged) {
                return publish();
            } else if (Clock::now() >= next) {
                scan();
            }
        } catch (const std::exception& error) {
            const auto* code = status.staged ? "AZCS003" : "AZCS002";
            status.staged = false;
            reject(Json::array({{{"code", code}, {"message", error.what()}}}));
            next = Clock::now() + std::chrono::seconds(1);
        }
        return false;
    }
};

ManagedBuildCoordinator::ManagedBuildCoordinator(AssetDatabase& db, ManagedBuildOptions options, ManagedBuildHost host)
    : state_(std::make_unique<State>(db, std::move(options), std::move(host))) {}
ManagedBuildCoordinator::~ManagedBuildCoordinator() = default;

void ManagedBuildCoordinator::setEnabled(bool enabled) {
    state_->checkOwner();
    if (state_->polling) throw std::logic_error("Cannot change auto-build access during publication");
    state_->status.enabled = enabled;
    if (!enabled) state_->pause();
}

bool ManagedBuildCoordinator::poll() { return state_->poll(); }
const ManagedBuildCoordinator::Status& ManagedBuildCoordinator::status() const noexcept { return state_->status; }
const DiagnosticStore& ManagedBuildCoordinator::diagnostics() const noexcept { return state_->problems.active; }
const std::vector<StructuredDiagnostic>& ManagedBuildCoordinator::problems() const noexcept { return state_->problems.entries; }
} // namespace azurerender
