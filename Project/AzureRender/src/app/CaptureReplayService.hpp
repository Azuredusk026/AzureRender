#pragma once

#include <vulkan/vulkan.h>
#include <nlohmann/json_fwd.hpp>

#include <cstdint>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <functional>
#include <string>

namespace azurerender {
class GameRuntime;
class LevelSession;
class ObservationRegistry;
struct ValidationCallbacks;
struct ValidationEndpoint;
namespace rhi { class IGpuAllocator; }

struct CaptureReplayConfig {
    std::filesystem::path sequenceDirectory;
    std::filesystem::path actions;
    std::uint64_t limit = 0;
    std::uint32_t fps = 60;
    bool fixedStep = false;
};

// One host-thread session. The allocator is borrowed until releaseAfterIdle.
// Only owned pixel bytes and a destination path cross the writer thread boundary.
class CaptureReplayService final {
public:
    CaptureReplayService();
    ~CaptureReplayService();
    CaptureReplayService(const CaptureReplayService&) = delete;
    CaptureReplayService& operator=(const CaptureReplayService&) = delete;

    void configure(CaptureReplayConfig config);
    bool sequence() const noexcept { return limit_ != 0; }
    bool done() const noexcept { return sequence() && captured_ >= limit_; }
    std::uint64_t captured() const noexcept { return captured_; }
    std::uint64_t screenshots() const noexcept { return screenshots_; }
    bool fixedStep() const noexcept { return fixedStep_; }
    float step() const noexcept { return step_; }
    float frameDelta() const noexcept { return started_ ? step_ : 0.0F; }
    double advance(float seconds) noexcept;

    void request(std::string label = {});
    bool needsReadback() const noexcept { return requested_ || captured_ < limit_; }
    VkBuffer acquire(rhi::IGpuAllocator& allocator, VkExtent2D size, VkFormat format, bool preview = false);
    void cancelUnsubmitted() noexcept;
    void submitted() noexcept;
    // The callback borrows RGBA pixels only until it returns, including when a
    // normal screenshot and a preview are requested on the same tick.
    using Preview = std::function<void(VkExtent2D, const std::uint8_t*)>;
    void complete(const std::filesystem::path& screenshotDirectory, const Preview& preview = {});
    void finishWrites();
    void releaseAfterIdle() noexcept;
    std::filesystem::path manifestPath() const;
    void writeManifest(const std::string& snapshot) const;

    bool replaying() const noexcept { return replaying_; }
    bool hasInput() const noexcept { return hasActions_ || replaying_; }
    void enqueue(const nlohmann::json& event, std::uint64_t frame);
    void apply(std::uint64_t frame, GameRuntime& game, LevelSession* levels);
    std::size_t routeFrames() const noexcept;
    bool acceptsRouteFrame() const noexcept;
    void appendRouteFrame(nlohmann::json frame);
    void appendReplayReport(nlohmann::json& report) const;

    void registerProbes(std::unique_ptr<ObservationRegistry> observations, ValidationCallbacks callbacks);
    void loadScript(const std::filesystem::path& path);
    void listen(ValidationEndpoint endpoint, const std::filesystem::path& output);
    nlohmann::json query(const std::string& name) const;
    void pump(std::uint64_t frame);
    bool hasProbes() const noexcept;
    bool probesComplete() const;
    void finishProbes(const std::filesystem::path& path, const nlohmann::json& metadata);
    void stopProbes();

private:
    struct State;
    std::unique_ptr<State> state_;
    std::uint64_t captured_ = 0, screenshots_ = 0, limit_ = 0;
    bool requested_ = false, fixedStep_ = false, started_ = false;
    bool hasActions_ = false, replaying_ = false;
    float step_ = 0;
    double time_ = 0;
};
} // namespace azurerender
