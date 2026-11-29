#pragma once
#include "runtime/RuntimeLifecycle.hpp"
#include "runtime/ModuleAssembly.hpp"
#include "runtime/GameRuntime.hpp"
#include "runtime/LevelSession.hpp"
#include "runtime/PresentationRuntime.hpp"
#include "runtime/IScriptRuntime.hpp"
#include "runtime/EngineSettings.hpp"

namespace azurerender {
struct RuntimeServices {
    RuntimeLifecycle* runtime;
    GameRuntime* game;
    IScriptRuntime* scripts;
    PresentationRuntime* presentation;
    AssetDatabase* assets;
};

struct EngineKernel {
    RuntimeLifecycle runtime;
    ModuleAssembly modules;
    std::unique_ptr<LevelSession> levels;
    std::unique_ptr<GameRuntime> game;
    std::unique_ptr<IScriptRuntime> scripts;
    std::unique_ptr<PresentationRuntime> presentation;
    SettingRegistry settings;

    RuntimeServices services() {
        return {&runtime,game.get(),scripts.get(),presentation.get(),levels?&levels->assets():nullptr};
    }
};
}
