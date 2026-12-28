#include "editor/GameBuildJob.hpp"
#include "platform/WindowsProcess.hpp"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <mutex>
#include <stdexcept>
#include <utility>
#include <vector>

namespace azurerender {
namespace {
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using Json = nlohmann::json;

#ifdef _WIN32
std::string readDigest(const Json& row, const char* key) {
    const auto value = row.at(key).get<std::string>();
    if (value.size() != 64 || value.find_first_not_of("0123456789abcdef") != std::string::npos)
        throw std::runtime_error("Invalid digest in publishing receipt");
    return value;
}

GameBuildReceipt readReceipt(const Json& data, const fs::path& install, GameBuildOptions options) {
    if (data.at("schemaVersion") != 1 || data.at("status") != "passed")
        throw std::runtime_error("Unsupported publishing receipt");
    GameBuildReceipt result;
    result.installation = install;
    result.projectId = data.at("projectId").get<std::string>();
    result.entry = data.at("entry").get<std::string>();
    const auto name = fs::u8path(result.entry);
    if (result.projectId.empty() || name.has_parent_path() || name.extension() != ".exe" ||
        result.entry.find_first_of("/\\:") != std::string::npos || result.entry.find('\0') != std::string::npos)
        throw std::runtime_error("Invalid native game entry");
    result.manifestSha256 = readDigest(data, "manifestSha256");
    result.files = data.at("files").get<std::uint64_t>();
    result.bytes = data.at("bytes").get<std::uint64_t>();
    if (!result.files || !result.bytes) throw std::runtime_error("Empty delivery receipt");
    if (options.filterExamples) {
        const auto& report = data.at("publicExamples");
        if (report.at("schemaVersion") != 1) throw std::runtime_error("Unsupported public example report");
        auto& examples = result.examples;
        examples.filtered = true;
        report.at("pinned").get_to(examples.pinned);
        report.at("referenced").get_to(examples.referenced);
        report.at("omitted").get_to(examples.omitted);
        report.at("omittedFiles").get_to(examples.omittedFiles);
        report.at("omittedBytes").get_to(examples.omittedBytes);
        std::sort(options.keepExamples.begin(), options.keepExamples.end());
        if (options.keepExamples != examples.pinned)
            throw std::runtime_error("Published example selection differs from the request");
    }
    if (options.archive) {
        const auto& zip = data.at("archive");
        result.archiveSha256 = readDigest(zip, "sha256");
        result.archiveBytes = zip.at("bytes").get<std::uint64_t>();
    }
    if (options.testLaunch) {
        const auto& capture = data.at("preview");
        result.previewSha256 = readDigest(capture, "previewSha256");
        result.previewFrames = capture.at("frames").get<unsigned>();
        result.previewWidth = capture.at("width").get<unsigned>();
        result.previewHeight = capture.at("height").get<unsigned>();
        if (!result.previewFrames || !result.previewWidth || !result.previewHeight)
            throw std::runtime_error("No frames returned by the native launcher");
    }
    return result;
}

// The process writes newline-delimited events. Retain the last stage separately
// from diagnostics so polling the workspace never reopens a growing log.
struct Output {
    std::string partial, detail;
    Json receipt;
    template<class OnStage>
    void append(const char* bytes, std::size_t count, OnStage stage) {
        partial.append(bytes, count);
        std::size_t end;
        while ((end = partial.find('\n')) != std::string::npos) {
            auto line = partial.substr(0, end);
            partial.erase(0, end + 1);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;
            if (line.rfind("[publish] ", 0) == 0) {
                const auto event = Json::parse(line.substr(10));
                if (event.at("schemaVersion") != 1) throw std::runtime_error("Unsupported publishing event");
                stage(event.at("stage").get<std::string>());
            } else if (line.rfind("[stage]", 0) == 0) {
                stage(line);
            } else if (line.front() == '{') {
                auto data = Json::parse(line, nullptr, false);
                if (!data.is_discarded() && data.value("status", "") == "passed") {
                    receipt = std::move(data);
                    continue;
                }
                detail += line + "\n";
            } else {
                detail += line + "\n";
            }
            if (detail.size() > 16384) detail.erase(0, detail.size() - 16384);
        }
        if (partial.size() > 65536) throw std::runtime_error("Publishing output line exceeds 64 KiB");
    }
};

struct Marker {
    fs::path path;
    bool sent = false;
    void send() {
        std::ofstream stream(path);
        if (!(stream << '1' << std::flush)) throw std::runtime_error("Cannot request publishing cancellation");
        sent = true;
    }
    ~Marker() {
        std::error_code ignored;
        if (sent) fs::remove(path, ignored);
    }
};
#endif
} // namespace

std::vector<std::string> GameBuildJob::installedExamples(const fs::path& install) {
    std::ifstream stream(install / "share/AzureRender/tools/public-examples.json");
    Json catalog;
    if (!(stream >> catalog) || catalog.at("schemaVersion") != 1)
        throw std::runtime_error("Missing or unsupported public example catalog");
    return catalog.at("roots").get<std::vector<std::string>>();
}

struct GameBuildJob::State {
    mutable std::mutex mutex;
    std::atomic<bool> closing{false};
    std::atomic<bool> closeGame{false};
    GameBuildStatus status{"starting", false, false, {}};

    void stage(const std::string& value, bool cancellable) {
        std::lock_guard lock(mutex);
        status.stage = value;
        status.canCancel = cancellable && !status.cancelRequested;
    }
    GameBuildStatus snapshot() const {
        std::lock_guard lock(mutex);
        return status;
    }
    bool cancel() {
        std::lock_guard lock(mutex);
        if (!status.canCancel) return false;
        status.canCancel = false;
        status.cancelRequested = true;
        return true;
    }
};

GameBuildJob::GameBuildJob(const fs::path& project, const fs::path& install, const fs::path& output,
                           GameBuildOptions options, GameBuildAction action, GameBuildReceipt previous)
    : state_(std::make_shared<State>()) {
    const auto engine = fs::absolute(install);
    const auto destination = fs::absolute(output);
    const auto source = fs::absolute(project);
    const auto state = state_;
    state->status.options = options;
    work_ = std::async(std::launch::async, [=] {
        const auto start = Clock::now();
        GameBuildResult result;
        result.outputDirectory = destination;
        result.action = action;
        result.receipt = previous;
        std::ofstream log;
        try {
            const auto directory = source.parent_path() / ".azure";
            fs::create_directories(directory);
            const auto path = directory / "game-build.log";
            log.open(path, std::ios::binary | std::ios::trunc);
            if (!log) throw std::runtime_error("Cannot open game build log: " + path.u8string());
            result.logFile = path;
            const auto tools = engine / "share/AzureRender/tools";
            const auto python = tools / "python/python.exe";
            const auto tool = tools / "build_game.py";
            if (!fs::is_regular_file(python))
                throw std::runtime_error("Installed Python builder runtime missing: " + python.u8string());
            if (!fs::is_regular_file(tool)) throw std::runtime_error("Game build tool missing: " + tool.u8string());
#ifdef _WIN32
            const bool modern = fs::is_regular_file(tools / "game_delivery.py");
            if (!modern && (options.archive || options.testLaunch || action != GameBuildAction::Publish))
                throw std::runtime_error("Reinstall the Release engine to enable delivery checks and ZIP output");
            if (options.filterExamples && (!modern || !fs::is_regular_file(tools / "game_public_assets.py")))
                throw std::runtime_error("Reinstall the Release engine to enable public example filtering");
            Marker marker{directory / ("cancel-build-" + std::to_string(start.time_since_epoch().count()))};
            std::vector<std::string> args{"-B", "-X", "utf8", tool.u8string()};
            if (action == GameBuildAction::Publish) {
                args.insert(args.end(), {"--project", source.u8string(), "--install", engine.u8string(),
                                         "--output", destination.u8string()});
                if (options.replace) args.emplace_back("--replace");
                if (options.testLaunch) args.emplace_back("--test-launch");
                if (options.filterExamples) {
                    args.emplace_back("--filter-examples");
                    for (const auto& root : options.keepExamples) args.emplace_back("--keep-example=" + root);
                }
            } else {
                args.insert(args.end(), {"--verify", destination.u8string()});
            }
            if (options.archive) args.emplace_back("--archive");
            if (modern) args.insert(args.end(), {"--events", "--cancel-file", marker.path.u8string()});
            state->stage("starting", modern);
            Output response;
            const auto update = [&](const std::string& stage) { state->stage(stage, modern && stage != "commit"); };
            WindowsProcess builder(python, args, tools, WindowsProcess::Streams::MergedOutput);
            bool exited = false;
            // The installed builder has two independent 1800 s project checks.
            const auto deadline = start + std::chrono::minutes(75);
            for (;;) {
                char buffer[4096];
                if (const auto size = builder.readAvailable(buffer, sizeof(buffer))) {
                    log.write(buffer, static_cast<std::streamsize>(size)).flush();
                    response.append(buffer, size, update);
                } else if (exited) {
                    break;
                } else {
                    exited = builder.exited(40);
                }
                if (!marker.sent && state->snapshot().cancelRequested) marker.send();
                if (Clock::now() >= deadline) {
                    builder.stop();
                    throw std::runtime_error("Game publishing exceeded its process deadline");
                }
            }
            response.append("\n", 1, update);
            const auto code = builder.exitCode();
            if (code == 2 && marker.sent && response.detail.find("Publishing cancelled") != std::string::npos) {
                result.cancelled = true;
                result.message = "Cancelled before commit";
            } else if (code || response.receipt.is_null()) {
                throw std::runtime_error(response.detail.empty() ? "Game builder returned no success receipt" : response.detail);
            } else if (!modern) {
                result.passed = true;
                result.message = response.receipt.dump();
            } else {
                auto current = readReceipt(response.receipt, engine, options);
                if (action != GameBuildAction::Publish) {
                    if (!previous.available() || previous.manifestSha256 != current.manifestSha256 ||
                        previous.archiveSha256 != current.archiveSha256 || previous.entry != current.entry ||
                        previous.projectId != current.projectId)
                        throw std::runtime_error("The package changed since this publishing receipt");
                } else {
                    result.receipt = std::move(current);
                }
                if (action == GameBuildAction::Play) {
                    state->stage("playing", false);
                    if (state->snapshot().cancelRequested) {
                        result.cancelled = true;
                    } else {
                        // Never launch a path from the editable form. Keep the test profile separate from player saves.
                        WindowsProcess game(destination / fs::u8path(previous.entry),
                                            {"--no-error-dialog", "--save-root", (directory / "playtest").u8string()},
                                            destination, WindowsProcess::Streams::MergedOutput);
                        while (!game.exited(100)) {
                            if (state->closeGame && game.requestWindowClose()) state->closeGame = false;
                            if (state->closing) {
                                game.stop();
                                break;
                            }
                        }
                        if (game.exitCode() != 0) throw std::runtime_error("Game failed. See captures/game-startup.log");
                    }
                }
                result.passed = !result.cancelled;
                result.message = result.cancelled ? "Cancelled before launch" : result.receipt.entry;
            }
#else
            throw std::runtime_error("Game publishing requires Windows x64");
#endif
        } catch (const std::exception& error) {
            result.passed = false;
            result.message = error.what();
            if (log) log << result.message << '\n';
        }
        state->stage("finished", false);
        result.milliseconds = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        return result;
    });
}

GameBuildJob::~GameBuildJob() {
    if (work_.valid()) {
        state_->closing = true;
        state_->cancel();
    }
}
bool GameBuildJob::ready() const {
    return work_.valid() && work_.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}
GameBuildStatus GameBuildJob::status() const { return state_->snapshot(); }
bool GameBuildJob::cancel() { return state_->cancel(); }
bool GameBuildJob::closeGame() {
    if (status().stage != "playing") return false;
    state_->closeGame = true;
    return true;
}
GameBuildResult GameBuildJob::finish() { return work_.get(); }

} // namespace azurerender
