#pragma once
#include "runtime/LevelSession.hpp"
#include "render/reload/RenderReloadService.hpp"
#include "render/reload/RenderReloadOptions.hpp"
#include "render/reload/SceneProgramSettings.hpp"
#include <set>

namespace azurerender {

// The source worker only captures references. LevelSession owns all transitions,
// including the first upload and the final, reversible host prepare callback.
struct LevelSession::SourceWatch {
    LevelSession& session;
    RenderReloadSettings options;
    std::set<std::filesystem::path> bound;
    std::uint64_t watchedRevision = 0;
    std::unique_ptr<RenderReloadService> service;

    SourceWatch(LevelSession& target, RenderReloadSettings settings)
        : session(target), options(std::move(settings)) {}

    static void selectPrograms(Level& level, const std::string& directory, std::shared_ptr<const void> lease) {
        if (const auto* previous = SceneProgramSettings::get(&level.scene.renderSettings))
            level.resourceKey = previous->sourceKey;
        SceneProgramSettings{directory, std::move(lease), level.resourceKey}.apply(level.scene.renderSettings);
        level.resourceKey += "|live:" + directory;
    }

    struct Revision final : StagedRenderReload {
        LevelSession& owner;
        const RenderReloadBatch& inputs;
        std::future<Candidate> loading;
        std::optional<Candidate> candidate;
        std::uint64_t request = 0, revision = 0;

        Revision(LevelSession& target, const RenderReloadBatch& batch) : owner(target), inputs(batch) {}
        bool stillApplicable() const override {
            return owner.generation_ == request && owner.revision_ == revision;
        }
        bool prepare() override {
            if (!revision) {
                request = owner.generation_;
                revision = owner.revision_;
                loading = owner.prepareCandidate(owner.reference_, true);
                return false;
            }
            if (!stillApplicable()) return true;
            if (!candidate) {
                if (loading.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
                candidate.emplace(loading.get());
                auto& level = candidate->level;
                for (auto& node : level.scene.nodes) {
                    for (auto& item : node.resolvedMaterials) {
                        auto& binding = item.second;
                        const auto path = std::filesystem::absolute(std::filesystem::u8path(binding.path)).lexically_normal();
                        if (auto it = inputs.materials.find(path); it != inputs.materials.end())
                            binding.snapshot = it->second;
                    }
                }
                if (inputs.directoryLease)
                    selectPrograms(level, inputs.directory.u8string(), inputs.directoryLease);
            }
            const ReloadPreparationScope background;
            return !owner.upload_ || owner.upload_(candidate->level);
        }
        void publish() override {
            if (candidate->level.reloadKey() == owner.level_.reloadKey()) {
                // Shader-only revisions keep live entities and script state.
                if (owner.prepare_) owner.prepare_(candidate->level);
                owner.level_ = std::move(candidate->level);
                owner.assets_ = std::move(candidate->assets);
                owner.error_.clear();
                ++owner.revision_;
            } else {
                owner.accept(std::move(*candidate));
            }
            owner.prepared_.clear();
        }
    };

    void poll() {
        if (watchedRevision != session.revision_) {
            std::set<std::filesystem::path> materials;
            for (const auto& node : session.level_.scene.nodes)
                for (const auto& item : node.resolvedMaterials) {
                    auto path = std::filesystem::u8path(item.second.path);
                    if (path.extension() == ".azurematerial") materials.insert(std::move(path));
                }
            if (!service || bound != materials) {
                auto settings = options;
                settings.materials.insert(settings.materials.end(), materials.begin(), materials.end());
                service = std::make_unique<RenderReloadService>(std::move(settings),
                    [this](const RenderReloadBatch& batch) { return std::make_unique<Revision>(session, batch); });
                bound = std::move(materials);
            }
            watchedRevision = session.revision_;
        }
        if (service) service->poll();
    }
};
} // namespace azurerender
