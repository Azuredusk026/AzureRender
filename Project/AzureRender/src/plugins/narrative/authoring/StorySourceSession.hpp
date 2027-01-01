#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <string>

namespace azurerender {
namespace narrative { class NarrativeCommandRegistry; struct AuthoringBindings; }
class EditorContext;
class EditService;
class StorySequencePreview;
struct Layered2DScene;
struct ScriptDatasetSnapshot;

namespace story {

inline constexpr char historyScope[] = "story.source";

// One owner per open document. The UI, operations, playback and workbench
// preview always observe the same last validated dataset and stage bindings.
class StorySourceSession final {
public:
    StorySourceSession(EditorContext&, EditService&, StorySequencePreview&,
                       std::shared_ptr<const narrative::AuthoringBindings> catalogBindings = {});
    ~StorySourceSession();
    StorySourceSession(const StorySourceSession&) = delete;
    StorySourceSession& operator=(const StorySourceSession&) = delete;

    // Bind the view without re-reading the dataset for every cursor revision.
    std::shared_ptr<const Layered2DScene> bindView(const std::filesystem::path& scene);
    nlohmann::json describe();
    nlohmann::json status() const;
    // A Project selection can be unbound. An Inspector selection follows the
    // component as its reference changes. Both share the same per-tab graph.
    void openAsset(const std::string& asset, const std::string& director = {});
    void followScene();
    void synchronize();
    const std::string& asset() const noexcept;
    const std::string& director() const noexcept;
    bool dirty() const;
    void save();
    void revert();
    std::uint64_t generation() const noexcept;
    const std::string& diagnostic() const noexcept;
    const nlohmann::json& document();
    // Only the authoring graph may contain unconnected required outputs.
    const nlohmann::json& editing();
    bool pendingRoutes() const noexcept;
    void writeGraph(nlohmann::json candidate);
    void discardRoutes();
    void arrange(const nlohmann::json& positions);
    const narrative::NarrativeCommandRegistry& commands();
    void write(nlohmann::json document);
    nlohmann::json instantiateCast(const nlohmann::json& request);
    void splitChapters();
    std::function<void()> checkpoint();
    ScriptDatasetSnapshot preview(const std::string& node, double seconds);

    void reload();
    bool watching() const noexcept;
    void setWatching(bool enabled);
    // Poll only at an idle authoring boundary. Workers read immutable inputs.
    void poll(std::chrono::steady_clock::time_point now);
    void noteBindingReuse() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace story
} // namespace azurerender
