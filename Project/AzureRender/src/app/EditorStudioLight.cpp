#include "app/EditorFrontend.hpp"
#include "app/AzureRenderApp.hpp"
#include "app/AzureRenderInternal.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "editor/EditorSession.hpp"
#include "extensions/IStudioLightReceiver.hpp"
#include <chrono>
#include <future>
#include <system_error>
#include <utility>

namespace azurerender {
using namespace internal;
namespace {
using Clock = std::chrono::steady_clock;
double milliseconds(Clock::time_point from, Clock::time_point to) {
    return std::chrono::duration<double, std::milli>(to - from).count();
}
}

// The asset scanner can supersede a light change with a full refresh. This
// runs after that scan, before acquiring an image or recording commands.
void EditorFrontend::refreshStudioLight() {
    auto& current = state_.editorLightRequest;
    if (!state_.editorReloadQueued || state_.editorSceneReload || !app_.sceneRenderer_) {
        current.reset();
        return;
    }
    // Keep a single decode in flight. A sequence of clicks only uploads the
    // last requested map. Other frames keep the resident light and its sky.
    auto& job = *current;
    if (job.decoded.valid() &&
        job.decoded.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;

    auto& session = *app_.runOptions_.editorSession;
    const auto& document = session.context().scene();
    const auto& pipeline = session.workbenchPresets().pipeline(session.context().renderSettings());
    const auto& resident = state_.editorRenderResources;
    if (!resident.onlyStudioLightChanged(document, pipeline)) {
        current.reset();
        // Undo during decode can make the resident scene current again.
        if (!resident.needsReload(document, pipeline)) {
            state_.editorReloadQueued = false;
            state_.preservingEditorScene = false;
        }
        return;
    }
    const auto& sky = document.renderSettings.sky;
    auto* receiver = dynamic_cast<IStudioLightReceiver*>(app_.sceneRenderer_.get());
    if (!sky.world.radiance || !receiver || !receiver->acceptsStudioLight(sky)) {
        current.reset();
        return;
    }
    const auto& path = sky.world.radiance->path;
    if (!job.decoded.valid() || job.path != path) {
        job.path = path;
        job.started = Clock::now();
        try {
            job.decoded = std::async(std::launch::async, [path] {
                return loadEnvironmentImage({path, EnvironmentProjection::Equirectangular});
            });
        } catch (const std::system_error&) {
            current.reset(); // Let the regular resource loader handle it.
        }
        return;
    }

    auto ready = std::move(job);
    current.reset();
    EditorRenderResourceState candidate;
    candidate.load(document, pipeline, [] {});
    const auto reject = [&](const std::exception& error) {
        state_.rejectedEditorResources = std::move(candidate);
        state_.editorReloadQueued = false;
        state_.preservingEditorScene = false;
        session.context().log(std::string("Environment update failed: ") + error.what());
    };
    EnvironmentImage image;
    try {
        image = ready.decoded.get();
    } catch (const std::exception& error) {
        reject(error);
        return;
    }
    const auto publish = Clock::now();
    vkCheck(vkDeviceWaitIdle(app_.gpu_.info().device), "vkDeviceWaitIdle(editor environment update)");
    app_.frameExecution_.retireAll();
    app_.drainGpuTimings();
    if (state_.renderViews) state_.renderViews->complete(app_.frameExecution_.completed());
    try {
        receiver->replaceStudioLight(candidate.loadedSky(), image);
    } catch (const std::exception& error) {
        reject(error);
        return;
    }
    app_.clearCameraTargets();
    state_.editorRenderResources = std::move(candidate);
    state_.rejectedEditorResources = {};
    state_.editorReloadQueued = false;
    state_.preservingEditorScene = false;
    const auto now = Clock::now();
    RuntimeDiagnostics::instance().info("editor", "Environment updated without reloading scene assets: " +
        std::to_string(milliseconds(ready.started, now)) + " ms, publish " +
        std::to_string(milliseconds(publish, now)) + " ms");
}
} // namespace azurerender
