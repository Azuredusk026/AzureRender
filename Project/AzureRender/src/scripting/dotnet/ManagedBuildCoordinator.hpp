#pragma once

#include "diagnostics/StructuredDiagnostic.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <vector>

namespace azurerender {
class AssetDatabase;

struct ManagedBuildAccess {
    bool playing = false, publishing = false, readOnly = false;
    bool writable() const noexcept { return !playing && !publishing && !readOnly; }
};

struct ManagedBuildOptions {
    std::filesystem::path compiler;
    std::chrono::milliseconds scanInterval{150}, debounce{250};
    bool enabled = false, buildOnStart = true;
    // The trusted compiler comes from the developer host, never a game document.
    static ManagedBuildOptions development();
};

struct ManagedBuildHost {
    std::function<ManagedBuildAccess()> access;
    std::function<void()> reload;
    // History belongs to the host. The coordinator's own store is the active set.
    DiagnosticStore* history = nullptr;
    std::string document;
};

// Owned by the editing host, independent of the lifetime of a Play session.
// The host outlives the coordinator and polls on the same thread as its asset database.
class ManagedBuildCoordinator final {
public:
    struct Status {
        bool enabled = false, ready = false, paused = false, compiling = false, staged = false;
        std::uint64_t builds = 0, published = 0, rejected = 0, discarded = 0, reentries = 0;
        std::size_t sources = 0, parsed = 0, behaviours = 0, newManifests = 0;
        double compileMs = 0;
    };

    ManagedBuildCoordinator(AssetDatabase&, ManagedBuildOptions, ManagedBuildHost);
    ~ManagedBuildCoordinator();
    ManagedBuildCoordinator(const ManagedBuildCoordinator&) = delete;
    ManagedBuildCoordinator& operator=(const ManagedBuildCoordinator&) = delete;

    void setEnabled(bool);
    bool poll();
    const Status& status() const noexcept;
    const DiagnosticStore& diagnostics() const noexcept;
    const std::vector<StructuredDiagnostic>& problems() const noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};
} // namespace azurerender
