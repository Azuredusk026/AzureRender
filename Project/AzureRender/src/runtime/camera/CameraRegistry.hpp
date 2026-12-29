#pragma once

#include "render/RenderCamera.hpp"
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace azurerender {

using CameraId = std::string;
enum class CameraRenderType { Base, Overlay, TargetTexture };

// A target is a borrowed view handle for the current frame. It is never
// serialized. Empty rendererId inherits the view owner's renderer.
struct CameraRenderRequest {
    CameraId cameraId;
    CameraRenderType renderType = CameraRenderType::Base;
    std::string rendererId;
    std::int64_t priority = 0;
    std::uint64_t targetHandle = 0;
    std::uint32_t volumeMask = UINT32_MAX;
    CameraId baseCamera;
    std::vector<CameraId> dependsOn;
    RenderCamera camera{{}, RenderCameraSource::GameCamera};
};

class ICameraSource {
public:
    using Submit = std::function<void(CameraRenderRequest)>;
    virtual ~ICameraSource() = default;
    // Synchronous emission. The registry keeps values, never scene pointers.
    virtual void collect(const Submit& submit) const = 0;
};

struct CameraStack {
    std::vector<CameraRenderRequest> ordered;
    [[nodiscard]] const CameraRenderRequest* base() const & noexcept;
    const CameraRenderRequest* base() const && = delete;
};

// One registry belongs to one output and assembly. A failing source cannot
// leave half a stack registered. clear() starts a new collection.
class CameraRegistry final {
public:
    void registerSource(const ICameraSource& source);
    void submit(CameraRenderRequest request);
    void clear() noexcept { cameras_.clear(); }
    // Single-view callers can select a lens before allocating any offscreen
    // targets. Only resolve() produces a validated, executable dependency order.
    [[nodiscard]] const CameraRenderRequest* primary() const & noexcept;
    const CameraRenderRequest* primary() const && = delete;
    [[nodiscard]] CameraStack resolve() const;
    [[nodiscard]] static bool prefersBase(const CameraRenderRequest& a,
                                          const CameraRenderRequest& b) noexcept;
private:
    std::map<CameraId, CameraRenderRequest> cameras_;
};

// The host may present an editor view, a diagnostic pose or a fallback in
// addition to live gameplay. Supplying game is optional for multi-view users.
class ViewportCameraSource final : public ICameraSource {
public:
    std::optional<CameraViewDescriptor> editor, diagnostic, game, fallback;
    void collect(const Submit& submit) const override;
};

RenderCamera selectRenderCamera(const std::optional<CameraViewDescriptor>& sceneView,
                                const std::optional<CameraViewDescriptor>& gameView,
                                const CameraViewDescriptor& fallback);
} // namespace azurerender
