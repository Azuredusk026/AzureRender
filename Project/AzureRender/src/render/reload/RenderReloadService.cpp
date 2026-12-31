#include "render/reload/RenderReloadService.hpp"
#include "render/reload/ShaderInputs.hpp"

#include "assets/DebouncedChanges.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"

#include <cstdlib>
#include <future>
#include <thread>

namespace azurerender {
namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
enum class Outcome { Baseline, Idle, Prepare, Publish, Restored, Stale };

struct Revision {
    RenderReloadBatch batch;
    std::unique_ptr<StagedRenderReload> action;
    reload::Snapshot verified;
};
} // namespace

RenderReloadSettings RenderReloadSettings::development(const std::filesystem::path& binaries) {
    RenderReloadSettings settings;
    settings.binaryRoot = binaries;
    const char* flag = std::getenv("AZURERENDER_LIVE_RELOAD");
    if (flag && *flag && std::string_view(flag) != "0")
        settings.catalog = std::string_view(flag) == "1" ? binaries.parent_path() / "shader-reload.json"
                                                        : std::filesystem::u8path(flag);
    return settings;
}

struct RenderReloadService::State {
    const RenderReloadSettings options;
    const Builder build;
    const std::thread::id owner = std::this_thread::get_id();
    Status status;
    DiagnosticStore diagnostics;
    Clock::time_point next{};
    std::atomic<bool> cancel{false};
    bool polling = false;

    // Only the worker or the owner has access to the following block at any
    // time. Completion of the future transfers ownership to the frame thread.
    std::unique_ptr<reload::ShaderInputs> inputs;
    DebouncedChanges<reload::Snapshot> changes;
    reload::Snapshot active;
    RenderReloadBatch published;
    std::unique_ptr<Revision> pending;
    std::uint64_t compiled = 0;
    std::future<Outcome> job;

    State(RenderReloadSettings settings, Builder builder)
        : options(std::move(settings)), build(std::move(builder)), changes(options.debounce) {
        if (!options.enabled() || !build || options.pollInterval < 1ms)
            throw std::invalid_argument("Invalid render reload configuration");
        published.directory = options.binaryRoot;
    }
    ~State() {
        cancel = true;
        if (job.valid()) job.wait();
    }

    Outcome scan() {
        if (!inputs) {
            auto reader = std::make_unique<reload::ShaderInputs>(options);
            active = reader->read();
            changes.baseline(active);
            inputs = std::move(reader);
            return Outcome::Baseline;
        }
        if (!changes.dirty() && !inputs->needsRead()) return Outcome::Idle;
        if (!changes.observe(inputs->read())) return Outcome::Idle;
        if (changes.observed() == active) return Outcome::Restored;
        auto nextRevision = std::make_unique<Revision>();
        nextRevision->batch = inputs->build(changes.observed(), active, published, cancel, compiled);
        if (cancel) return Outcome::Stale;
        nextRevision->action = build(nextRevision->batch);
        if (!nextRevision->action) throw std::runtime_error("Reload builder returned no candidate");
        pending = std::move(nextRevision);
        return Outcome::Prepare;
    }

    Outcome verify() {
        // Includes or materials may have changed during pipeline creation or
        // multi-frame uploads. A superseded result never reaches the live slot.
        auto latest = inputs->read();
        if (latest == changes.observed()) {
            pending->verified = std::move(latest);
            return Outcome::Publish;
        }
        changes.observe(std::move(latest));
        changes.rearm();
        return Outcome::Stale;
    }

    void report(StructuredDiagnostic issue) {
        pending.reset();
        status.busy = false;
        status.compilations = compiled;
        next = Clock::now() + options.pollInterval;
        if (!diagnostics.query({{"code", issue.code}, {"message", issue.message}, {"path", issue.path},
                                {"line", issue.line}}).at("entries").empty()) return;
        ++status.failures;
        RuntimeDiagnostics::instance().warning(issue.source, issue.path + "(" + std::to_string(issue.line) +
                                               "): " + issue.code + " " + issue.message);
        diagnostics = {};
        diagnostics.record(std::move(issue));
    }

    void tick() {
        if (job.valid()) {
            if (job.wait_for(0ms) != std::future_status::ready) return;
            const auto result = job.get();
            status.compilations = compiled;
            next = Clock::now() + options.pollInterval;
            status.busy = changes.dirty();
            switch (result) {
            case Outcome::Baseline: status.ready = true; return;
            case Outcome::Restored: diagnostics = {}; return;
            case Outcome::Idle: return;
            case Outcome::Stale:
                pending.reset();
                ++status.discarded;
                return;
            case Outcome::Publish: {
                if (!pending->action->stillApplicable()) {
                    pending.reset();
                    changes.rearm();
                    ++status.discarded;
                    return;
                }
                pending->action->publish();
                published = std::move(pending->batch);
                active = std::move(pending->verified);
                status.generation = published.generation;
                diagnostics = {};
                pending.reset();
                return;
            }
            case Outcome::Prepare: break;
            }
        }
        if (pending) {
            status.busy = true;
            if (pending->action->prepare())
                job = std::async(std::launch::async, [this] { return verify(); });
        } else if (Clock::now() >= next) {
            job = std::async(std::launch::async, [this] { return scan(); });
        }
    }
};

RenderReloadService::RenderReloadService(RenderReloadSettings settings, Builder builder)
    : state_(std::make_unique<State>(std::move(settings), std::move(builder))) {}
RenderReloadService::~RenderReloadService() = default;

void RenderReloadService::poll() {
    auto& s = *state_;
    if (s.owner != std::this_thread::get_id() || s.polling)
        throw std::logic_error("Render reload requires a non-reentrant frame owner");
    s.polling = true;
    try {
        s.tick();
    } catch (const reload::Problem& problem) {
        s.report(problem.entry);
    } catch (const std::exception& error) {
        auto path = s.options.catalog;
        if (s.pending && !s.pending->batch.materials.empty()) path = s.pending->batch.materials.begin()->first;
        s.report(reload::Problem(path, 1, "PipelineBuild", error.what()).entry);
    }
    s.polling = false;
}
const RenderReloadService::Status& RenderReloadService::status() const noexcept { return state_->status; }
const DiagnosticStore& RenderReloadService::diagnostics() const noexcept { return state_->diagnostics; }
} // namespace azurerender
