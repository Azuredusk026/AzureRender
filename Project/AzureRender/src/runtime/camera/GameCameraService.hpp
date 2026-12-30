#pragma once
#include "runtime/camera/CameraRegistry.hpp"
#include "ecs/CameraComponents.hpp"
#include "render/ReferenceCameraCalibration.hpp"
#include <optional>
#include <string>
#include <string_view>
namespace azurerender {
namespace ecs { class World; }
class ComponentRegistry;
class RuntimeLifecycle;
struct RenderSettings;
struct SceneDocument;
namespace scene {struct SceneDescription;}
struct GameCameraSelection {
    std::optional<CameraViewDescriptor> view;
    std::string node;
    std::string diagnostic;
    std::optional<ReferenceCameraView> referenceView;
    std::string referenceName;
    bool referenceRejected=false;
    std::string fadingTarget;
    float targetOpacity=1;
};
CameraViewDescriptor gameCameraView(const game::GameCamera& camera,const std::array<float,16>& world);

// Stable target names belong to scene data. A host supplies only handles for
// the current view generation. No reference to the bindings survives collection.
using CameraTargetBindings = std::map<std::string, std::uint64_t>;
CameraRenderType cameraOutputType(std::string_view type, std::string_view target, std::string_view base);

class GameCameraSource final : public ICameraSource {
public:
    GameCameraSource(RuntimeLifecycle& runtime, const scene::SceneDescription& scene,
                     const ReferenceCameraViews* references = nullptr,
                     const CameraTargetBindings* targets = nullptr)
        : runtime_(runtime), scene_(scene), references_(references), targets_(targets) {}
    void collect(const Submit& submit) const override;
    [[nodiscard]] GameCameraSelection primary() const;

private:
    void enumerate(const Submit& submit, GameCameraSelection* lens) const;
    RuntimeLifecycle& runtime_;
    const scene::SceneDescription& scene_;
    const ReferenceCameraViews* references_;
    const CameraTargetBindings* targets_;
};

RenderSettings resolveCameraSettings(const CameraRenderRequest& request, const RenderSettings& base,
                                     const ecs::World& world, const ComponentRegistry& registry,
                                     double seconds, float defaultScatter = .6F);

// Resolves authored cameras from the interpolated scene and live components.
// Highest priority wins; equal priorities use the stable node identifier.
GameCameraSelection resolveGameCamera(RuntimeLifecycle& runtime,const SceneDocument& scene);
GameCameraSelection resolveGameCamera(RuntimeLifecycle& runtime,const scene::SceneDescription& scene);
GameCameraSelection resolveGameCamera(RuntimeLifecycle& runtime,const scene::SceneDescription& scene,const ReferenceCameraViews& views);
}
