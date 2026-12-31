#pragma once

#include "diagnostics/StructuredDiagnostic.hpp"

#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <vector>

namespace azurerender {
struct MaterialData;

struct RenderReloadSettings {
    // Empty catalog watches only the explicitly bound materials. Empty outputs
    // selects every GLSL program in the build catalog, including its variants.
    std::filesystem::path catalog, binaryRoot;
    // Optional host-owned scratch directory. Only unique child directories are retired.
    std::filesystem::path stagingParent;
    std::vector<std::string> outputs;
    std::vector<std::string> outputPrefixes;
    std::vector<std::filesystem::path> materials;
    bool retainAllBinaries = false;
    std::chrono::milliseconds pollInterval{120}, debounce{180};
    // Only enabled in an explicitly opted-in developer process.
    static RenderReloadSettings development(const std::filesystem::path& binaries);
    bool enabled() const noexcept { return !catalog.empty() || !materials.empty(); }
};

struct RenderReloadBatch {
    std::filesystem::path directory;
    // A lease is required only for users which read modules lazily.
    std::shared_ptr<const void> directoryLease;
    std::vector<std::string> programs;
    std::map<std::filesystem::path, std::shared_ptr<const MaterialData>> materials;
    std::uint64_t generation = 0;
};

// Constructors run on the compilation worker. Advance owner-only work such as
// uploads in prepare(). Publish only at the caller's next safe frame boundary.
class StagedRenderReload {
public:
    virtual ~StagedRenderReload() = default;
    virtual bool prepare() { return true; }
    virtual bool stillApplicable() const { return true; }
    virtual void publish() = 0;
};

class RenderReloadService final {
public:
    using Builder = std::function<std::unique_ptr<StagedRenderReload>(const RenderReloadBatch&)>;
    struct Status {
        bool ready = false, busy = false;
        std::uint64_t generation = 0, compilations = 0, discarded = 0, failures = 0;
    };
    RenderReloadService(RenderReloadSettings, Builder);
    ~RenderReloadService();
    RenderReloadService(const RenderReloadService&) = delete;
    RenderReloadService& operator=(const RenderReloadService&) = delete;

    // The owning thread calls poll before graph declaration. It never joins a
    // running compiler. Destruction joins it before layouts and devices retire.
    void poll();
    const Status& status() const noexcept;
    const DiagnosticStore& diagnostics() const noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};
} // namespace azurerender
