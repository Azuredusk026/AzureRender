#pragma once

#include <cstdint>
#include <filesystem>
#include <future>
#include <memory>
#include <string>
#include <vector>

namespace azurerender {

enum class GameBuildAction { Publish, Verify, Play };

struct GameBuildOptions {
    bool replace = false;
    bool archive = false;
    bool testLaunch = false;
    bool filterExamples = false;
    std::vector<std::string> keepExamples;
};

struct GameExampleReport {
    bool filtered = false;
    std::vector<std::string> pinned, referenced, omitted;
    std::uint64_t omittedFiles = 0, omittedBytes = 0;
};

struct GameBuildReceipt {
    std::filesystem::path installation;
    std::string projectId, entry, manifestSha256, archiveSha256, previewSha256;
    std::uint64_t files = 0, bytes = 0, archiveBytes = 0;
    unsigned previewFrames = 0, previewWidth = 0, previewHeight = 0;
    GameExampleReport examples;
    bool available() const noexcept { return !manifestSha256.empty(); }
};

struct GameBuildResult {
    GameBuildAction action = GameBuildAction::Publish;
    bool passed = false, cancelled = false;
    std::string message;
    double milliseconds = 0;
    std::filesystem::path outputDirectory, logFile;
    GameBuildReceipt receipt;
};

struct GameBuildStatus {
    std::string stage;
    bool canCancel = false, cancelRequested = false;
    GameBuildOptions options;
};

class GameBuildJob final {
public:
    static std::vector<std::string> installedExamples(const std::filesystem::path& install);
    GameBuildJob(const std::filesystem::path& project, const std::filesystem::path& install,
                 const std::filesystem::path& output, GameBuildOptions options,
                 GameBuildAction action = GameBuildAction::Publish, GameBuildReceipt previous = {});
    ~GameBuildJob();
    bool ready() const;
    GameBuildStatus status() const;
    bool cancel();
    bool closeGame();
    GameBuildResult finish();

private:
    struct State;
    std::shared_ptr<State> state_;
    std::future<GameBuildResult> work_;
};

} // namespace azurerender
