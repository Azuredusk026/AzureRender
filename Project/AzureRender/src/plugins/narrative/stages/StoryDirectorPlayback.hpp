#pragma once

#include "narrative/NarrativeExecutor.hpp"
#include "runtime/IRuntimeService.hpp"
#include "ecs/World.hpp"
#include <exception>
#include <optional>
#include <vector>

namespace azurerender {
class AssetDatabase;
namespace narrative {

// The game owns the service. Program inputs are immutable snapshots and the
// service has no dependency on a panel, a script library or an active camera.
class StoryDirectorPlayback final : public IRuntimeService {
public:
    using Program = std::shared_ptr<const NarrativeProgram>;
    struct Preview {
        Program program;
        std::string asset, director, node;
        double seconds = 0.;
    };
    explicit StoryDirectorPlayback(const AssetDatabase& assets);
    StoryDirectorPlayback(const AssetDatabase& assets, Preview preview);
    void onMount(RuntimeLifecycle&) override;
    void onSceneChanged(RuntimeLifecycle&) override;
    void onStepBegin(RuntimeLifecycle&, double dt) override;
    const NarrativeExecutor* active() const;
    void advance(const std::string& choice = {});
    nlohmann::json status() const;
    const std::string& error() const { return error_; }
private:
    struct Instance {
        ecs::EntityHandle owner;
        std::string director, asset;
        NarrativeExecutor player;
        double waiting = 0.;
        bool failed = false;
    };
    const AssetDatabase& assets_;
    std::optional<Preview> preview_;
    std::optional<std::uint64_t> revision_;
    std::vector<Instance> instances_;
    std::string error_;
    Instance* foreground();
    void fail(Instance&, const std::exception&);
};
} // namespace narrative
} // namespace azurerender
