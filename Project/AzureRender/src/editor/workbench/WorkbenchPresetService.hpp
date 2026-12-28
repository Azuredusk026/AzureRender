#pragma once

#include "render/RenderSettings.hpp"
#include "editor/workbench/LayeredSequencePreview.hpp"
#include <cstddef>
#include <functional>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <vector>

namespace azurerender {
class EditorContext;
class EditorSession;
class EditRegistry;

// Owned by one editor document. Only the frame's copy of RenderSettings receives
// these values. The explicit apply-to-level command edits a transaction candidate.
class WorkbenchPresetService final {
public:
    static constexpr unsigned schemaVersion = 1;
    static constexpr std::size_t maxNameBytes = 80;
    static constexpr std::size_t maxDrafts = 64;
    static const nlohmann::json& valueSchema();

    void setCatalog(const std::vector<RenderPipelineSelection>& pipelines,
                    const std::vector<std::string>& features, bool dynamicSupported,
                    std::function<void(const RenderPipelineSelection&)> validator = {});
    const std::vector<RenderPipelineSelection>& pipelines() const noexcept { return pipelines_; }
    const std::vector<std::string>& features() const noexcept { return features_; }
    bool dynamicSupported() const noexcept { return dynamicSupported_; }
    bool active() const noexcept { return static_cast<bool>(overlay_); }
    const std::optional<RenderPipelineSelection>& pipeline(const RenderSettings& level) const noexcept;
    std::optional<std::uint32_t> sampling() const noexcept;
    std::optional<RenderSettings::RenderPath> renderPath() const noexcept;
    std::optional<float> localLightStrength() const noexcept;
    std::optional<unsigned> layeredView() const noexcept;
    // Use before selecting a renderer or allocating sampling-dependent targets.
    void applyAllocation(RenderSettings&) const;
    void apply(RenderSettings&) const;
    // Called once after other preview sources. The inactive path performs no copies.
    void previewFrame(RenderSettings&, float inheritedScatter = .6F);

    RenderSettings controls(const EditorContext&);
    LayeredSequencePreview& sequence() { return sequence_; }
    const LayeredSequencePreview& sequence() const { return sequence_; }
    const std::string& postView() const { return postView_; }
    static bool hasStorage(const EditorContext&);
    const std::string& draftName() const noexcept { return name_; }
    std::vector<std::string> draftNames(const EditorContext&);
    nlohmann::json draftValues(const EditorContext&, const std::string& name);

private:
    friend void registerWorkbenchPresetOperations(EditRegistry&, EditorSession&);
    using Json = nlohmann::json;
    struct Overlay;
    struct Library;
    std::shared_ptr<const Overlay> overlay_;
    LayeredSequencePreview sequence_;
    std::string postView_ = "output";
    std::shared_ptr<const Library> library_;
    std::vector<RenderPipelineSelection> pipelines_;
    std::vector<std::string> features_;
    bool dynamicSupported_ = false;
    std::function<void(const RenderPipelineSelection&)> validator_;
    std::string name_ = "Draft 1";
    std::string loadError_;

    struct FrameControls {
        RenderSettings::RenderPath path;
        float localLight, outline, shadowRadius;
        BloomSettings bloom;
        GradeSettings grade;
        ScreenLensSettings lens;
        SkySettings sky;
        RenderSettings::Layered layered;
        std::optional<std::uint32_t> sampling;
    };
    bool observeNextFrame_ = false;
    std::optional<FrameControls> beforeOverlay_;
    std::shared_ptr<const Overlay> compile(const Json&, bool checkDevice) const;
    void setName(const std::string&);
    void preview(const Json&);
    void releaseOverride(const std::string& field);
    void reload(const EditorContext&);
    void ensureLoaded(const EditorContext&);
    void changeDraft(const EditorContext&, const std::string&, bool remove, bool replace);
    void applyDraft(const EditorContext&, const std::string&);
    Json describe(const EditorContext&, bool includeDrafts);
    std::function<void()> checkpoint();
    std::function<void()> diskCheckpoint(const EditorContext&);
};

void registerWorkbenchPresetOperations(EditRegistry&, EditorSession&);
}  // namespace azurerender
