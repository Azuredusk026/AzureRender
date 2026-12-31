#include "app/MainViewCamera.hpp"
#include "app/QaProfile.hpp"
#include "ecs/PostProcessVolume.hpp"
#include "render/ViewClipRange.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "runtime/RuntimeLifecycle.hpp"
#include "runtime/camera/GameCameraService.hpp"
#include "scene/SceneDescription.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace azurerender;

namespace {
void check(bool ok, const char* error) {
    if (!ok) throw std::runtime_error(error);
}

void layers() {
    SceneDocument scene;
    scene.nodes = {{"left", "Left"}, {"right", "Right"}};
    RuntimeLifecycle runtime;
    runtime.loadScene(scene);
    auto& world = runtime.world();
    const auto left = runtime.entity("left"), right = runtime.entity("right");
    game::GameCamera camera;
    camera.priority = 9;
    camera.farPlane = 12;
    world.addComponent(left, camera);
    camera.priority = 1;
    world.addComponent(right, camera);
    game::CameraOutput route;
    route.volumeMask = 1;
    world.addComponent(left, route);
    route.volumeMask = 2;
    world.addComponent(right, route);

    ecs::PostProcessVolumeComponent volume;
    volume.enabled = true;
    volume.channelMask = ecs::PostProcessVolumeComponent::Exposure;
    volume.exposureEv = 2;
    world.addComponent(world.createEntity(), volume);
    const auto effect = world.createEntity();
    volume.channelMask = 0;
    volume.layer = 1;
    world.addComponent(effect, volume);
    ScreenLensSettings lens;
    lens.rain = 1;
    world.addComponent(effect, lens);

    const auto selected = resolveGameCamera(runtime, scene);
    check(selected.node == "left", "Camera priority changed");
    const auto captured = MainViewCamera::capture(selected, runtime);
    check(captured.volumeMask == 1, "Selected camera output missing");
    const CameraViewDescriptor fallback;
    const QaProfile qa;
    const std::optional<CameraViewDescriptor> none;
    const MainViewCamera::Input input{fallback.position, fallback.target, false, none, &world, 0, .6F, qa, nullptr};

    for (const auto mask : {0u, 1u, 2u, 3u, 1u << 31, UINT32_MAX}) {
        world.tryGet<game::CameraOutput>(left)->volumeMask = mask;
        CameraRegistry registry;
        const auto description = scene.renderDescription();
        registry.registerSource(GameCameraSource(runtime, description));
        const auto* primary = registry.primary();
        check(primary && primary->volumeMask == mask, "Camera registry lost layer mask");
        RenderSettings current;
        const auto reference = resolveCameraSettings(*primary, current, world, runtimeComponentRegistry(), 0);
        const auto view = MainViewCamera::capture(selected, runtime).resolve(current, input);
        check(view.source == RenderCameraSource::GameCamera && current.cameraView &&
              current.cameraFar == 12 && current.shadowDistance == reference.shadowDistance,
              "Live lens lost the selected camera");
        check(current.grade.exposureEv == ((mask & 1) ? 2.F : 0.F) &&
              current.lens.rain == ((mask & 2) ? 1.F : 0.F) &&
              static_cast<bool>(current.featureSettings) == ((mask & 2) != 0),
              "Live camera leaked a volume layer");
        check(current.grade.exposureEv == reference.grade.exposureEv &&
              current.lens.rain == reference.lens.rain, "Live and registry view volumes disagree");
    }

    RenderSettings previous;
    (void)captured.resolve(previous, input);
    check(previous.lens.rain == 0 && previous.grade.exposureEv == 2,
          "Output mutation changed an earlier frame");
    RenderSettings editing;
    editing.cameraView = fallback;
    auto editor = input;
    editor.editing = true;
    const auto fromEditor = captured.resolve(editing, editor);
    check(fromEditor.source == RenderCameraSource::SceneView && editing.lens.rain == 1,
          "Editor inherited the game lens mask");

    std::optional<CameraViewDescriptor> pose = fallback;
    pose->intent = CameraViewIntent::ExplicitOverride;
    pose->position[0] += 3;
    RenderSettings diagnostic;
    const auto overrideView = captured.resolve(diagnostic, {fallback.position, fallback.target, false,
        pose, &world, 0, .6F, qa, nullptr});
    check(overrideView.source == RenderCameraSource::Diagnostic && diagnostic.cameraFar == 12 &&
          diagnostic.cameraView->position == pose->position && diagnostic.grade.exposureEv == 2 &&
          diagnostic.lens.rain == 0, "Pose override lost game clip range or layers");

    GameCameraSelection free;
    free.view = fallback;
    check(MainViewCamera::capture(free, runtime).volumeMask == UINT32_MAX, "Free camera mask");
    free.node = "removed";
    check(MainViewCamera::capture(free, runtime).volumeMask == UINT32_MAX, "Missing camera mask");
    QaProfile showcase;
    showcase.showcase = true;
    RenderSettings book;
    const auto untargeted = MainViewCamera{}.resolve(book, {fallback.position, fallback.target,
        false, none, &world, 0, .6F, showcase, nullptr});
    check(untargeted.source == RenderCameraSource::Fallback && !book.cameraView &&
          book.grade.exposureEv == 2 && book.lens.rain == 1, "Fallback lens or default layers changed");
}

void tinyInterval() {
    MainViewCamera source{CameraViewDescriptor{}};
    auto& view = *source.game;
    view.nearPlane = 100;
    view.farPlane = std::nextafter(view.nearPlane, 101.F);
    RenderSettings settings;
    settings.shadowDistance = 10;
    const std::optional<CameraViewDescriptor> none;
    const QaProfile qa;
    const MainViewCamera::Input input{view.position, view.target, false, none, nullptr, 0, .6F, qa, nullptr};
    (void)source.resolve(settings, input);
    check(settings.cameraNear < settings.shadowDistance && settings.shadowDistance == settings.cameraFar,
          "Rounded shadow range collapsed onto near plane");
    RenderSettings invalid;
    invalid.shadow.cascadeFractions.two = std::array<float, 1>{.5F};
    bool rejected = false;
    try {
        (void)source.resolve(invalid, input);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && !invalid.cameraView && invalid.cameraNear == .1F,
          "Collapsed cascade published a lens before rejection");
}
} // namespace

int main() {
    try {
        layers();
        tinyInterval();
        std::cout << "Verified primary camera, six masks, overrides and narrow clip ranges\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
