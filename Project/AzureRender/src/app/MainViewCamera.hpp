#pragma once

#include "render/RenderCamera.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace azurerender {
class ISceneRenderer;
class RuntimeLifecycle;
struct GameCameraSelection;
struct QaProfile;
struct RenderSettings;
namespace ecs { class World; }

// Snapshot the selected camera's output while its entity is still current.
// No scene node or component reference survives the input phase.
struct MainViewCamera {
    std::optional<CameraViewDescriptor> game;
    std::uint32_t volumeMask = UINT32_MAX;

    static MainViewCamera capture(const GameCameraSelection&, RuntimeLifecycle&);

    struct Input {
        const std::array<float, 3>& position;
        const std::array<float, 3>& target;
        bool editing;
        const std::optional<CameraViewDescriptor>& pose;
        const ecs::World* world;
        double seconds;
        float scatter;
        const QaProfile& profile;
        const ISceneRenderer* renderer;
    };
    [[nodiscard]] RenderCamera resolve(RenderSettings&, const Input&) const;
};
} // namespace azurerender
