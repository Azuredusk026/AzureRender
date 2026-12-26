#pragma once

#include "render/graph/RenderGraphSnapshot.hpp"
#include "ui/NodeGraphCanvas.hpp"
#include <nlohmann/json_fwd.hpp>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace azurerender {
class EditorSession;
class EditRegistry;

// Main-thread value snapshot. All durations use milliseconds, with -1 for
// unavailable queries. passMs uses declaration IDs, never display names.
struct FrameRenderTelemetry {
    RenderGraphSnapshot graph;
    std::vector<float> passMs;
    std::uint64_t submission = 0;
    unsigned width = 0, height = 0;
    std::string pipeline, path, condition;
    float frameMs = -1, localMs = -1, recordMs = -1;
    float fovDegrees = 0;
    bool localRecording = false;
    void setPassTimes(const std::vector<float>& inExecutionOrder);
};

struct TimingStats {
    float current = -1, mean = -1, median = -1, p95 = -1;
    std::size_t samples = 0;
};

struct TelemetryPin {
    std::string condition;
    TimingStats gpuFrame, gpuLocal, cpuRecord;
    std::vector<std::pair<std::string, TimingStats>> passes;
    bool localRecording = false;
};

struct GraphViewState {
    ui::NodeGraphCanvasState canvas;
    bool frozen = false, buffers = true, transients = true, barriers = true;
    bool groups = true, telemetry = false, hud = true, clean = false;
};

// A renderer can supply a read-only preview through an existing diagnostic
// mode. It owns any copied image and synchronization. The UI never borrows a
// transient VkImage or interprets a physical alias slot as a stable handle.
class ITransientResourceProbe {
public:
    virtual ~ITransientResourceProbe() = default;
    virtual std::optional<std::string> diagnostic(const FrameRenderTelemetry&, unsigned resource) const = 0;
};

class RenderTelemetry {
public:
    static constexpr std::size_t historyLimit = 180, pinLimit = 4;
    const GraphViewState& state() const noexcept { return view_; }
    const FrameRenderTelemetry* latest() const noexcept { return latest_ ? &*latest_ : nullptr; }
    // Aligned by accepted publication, oldest first. A -1 leaves a gap in the plot.
    const std::vector<float>& gpuFrame() const noexcept { return gpuFrame_; }
    const std::vector<float>& gpuLocal() const noexcept { return gpuLocal_; }
    const std::vector<float>& cpuRecord() const noexcept { return cpuRecord_; }
    const std::vector<TelemetryPin>& pins() const noexcept { return pins_; }
    void publish(FrameRenderTelemetry frame);
    TimingStats statistics(unsigned pass) const;
    TelemetryPin currentPin() const;

    void registerDiagnostic(std::string resource, std::string mode);
    void setDiagnostics(const std::vector<std::string>& modes);
    void setProbe(std::shared_ptr<const ITransientResourceProbe> probe) { probe_ = std::move(probe); }
    std::optional<unsigned> diagnostic(unsigned resource) const;
    bool canPreview(unsigned resource) const { return diagnostic(resource).has_value(); }
    nlohmann::json describe() const;

private:
    friend void registerGraphOperations(EditRegistry&, EditorSession&);
    void setView(const nlohmann::json&);
    GraphViewState view_;
    std::optional<FrameRenderTelemetry> latest_;
    std::vector<float> gpuFrame_, gpuLocal_, cpuRecord_;
    std::vector<std::vector<float>> passHistory_;
    std::vector<TelemetryPin> pins_;
    std::map<std::string, std::string> diagnostics_;
    std::vector<std::string> modes_;
    std::shared_ptr<const ITransientResourceProbe> probe_;
};

nlohmann::json encodeCanvas(const ui::NodeGraphCanvasState&);
void registerGraphOperations(EditRegistry&, EditorSession&);
} // namespace azurerender
