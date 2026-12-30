#pragma once

namespace azurerender {
struct SkySettings;
struct EnvironmentImage;

// Features advertising this capability sample the current frame's world
// without keeping the previous environment or derived resources alive.
inline constexpr char kPerFrameStudioLight[] = "studio-light.per-frame";

// Optional view service. Only call the publication step on the render thread
// after all frame submissions retire. An exception keeps the old sky intact.
class IStudioLightReceiver {
public:
    virtual ~IStudioLightReceiver() = default;
    [[nodiscard]] virtual bool acceptsStudioLight(const SkySettings&) const = 0;
    virtual void replaceStudioLight(const SkySettings&, const EnvironmentImage&) = 0;
};
} // namespace azurerender
