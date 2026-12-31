#pragma once

#include "editor/plugins/ProjectView.hpp"
#include "extensions/EditorExtensions.hpp"
#include "render/RenderSettings.hpp"

#include <chrono>
#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct ExpressionPose;

namespace azurerender {
class EditorSession;
class EditorContext;
class EditRegistry;
struct NodeAnimationFrame;

// A project may opt in with a versioned, data-only study manifest.
// All choices belong to the editor session. Saving a level never writes these overrides.
class NprStudy final : public ProjectView {
public:
    const char* detailPanel() const noexcept override { return "npr-study"; }
    const char* layout() const noexcept override { return studyChrome_ ? "study-focus" : "npr-study"; }
    const char* reportKey() const noexcept override { return "nprStudy"; }
    std::vector<Document> preloadDocuments() const override {
        std::vector<Document> result;
        if (preload_) for (const auto& scene : scenes_) result.push_back({scene.file,scene.path});
        return result;
    }
    struct Scene {
        std::string file,label,camera,subject;
        unsigned clip=0;
        double seconds=0,initialTime=0;
        bool animate=false;
        std::filesystem::path path;
    };
    struct Metrics {
        unsigned frames=0;
        double median=0,p95=0,maximum=0;
    };
    static NprStudy load(const EditorContext&);
    bool enabled() const noexcept override {return !scenes_.empty();}
    bool active() const noexcept override {return index_<scenes_.size();}
    const Scene& current() const {return scenes_.at(index_);}
    const std::vector<Scene>& scenes() const noexcept {return scenes_;}
    unsigned index() const noexcept {return index_;}
    unsigned path() const noexcept {return path_;}
    unsigned layer() const noexcept {return layer_;}
    bool showsLocalLighting() const noexcept override {return layer_==0 || layer_==3;}
    bool showsCreases() const noexcept {return layer_!=2 && layer_!=4;}
    bool usesCreaseStrength() const noexcept override {return showsCreases() && layer_!=5 && outline_;}
    bool preload() const noexcept {return preload_;}
    const std::string& posePreset() const noexcept {return posePreset_;}
    const std::string& poseLabel() const noexcept {return poseLabel_;}
    bool showPoseToggle() const noexcept {return showPoseToggle_;}
    bool preservePathAcrossScenes() const noexcept {return preservePathAcrossScenes_;}
    bool compactToolbar() const noexcept override {return studyChrome_;}
    std::string_view editorChrome() const noexcept {return studyChrome_ ? "study" : "standard";}
    unsigned renderWidth() const noexcept override {return renderWidth_;}
    unsigned renderHeight() const noexcept override {return renderHeight_;}
    bool frozen() const noexcept {return frozen_;}
    bool outline() const noexcept {return outline_;}
    bool cleanView() const noexcept override {return active() && clean_;}
    bool dynamicSupported() const noexcept {return dynamicSupported_;}
    float strength() const noexcept {return strength_;}
    double time() const noexcept {return time_;}
    bool selectDocument(const EditorContext&) override;
    void synchronize(EditorSession&,bool dynamic,unsigned initialPath) override;
    void advance(double delta) override;
    void pose(std::vector<NodeAnimationFrame>&) const override;
    void apply(RenderSettings&,const rhi::LocalReadReport&,
               std::optional<RenderSettings::RenderPath> previewPath = {},
               std::optional<float> previewStrength = {}) override;
    void preview(const nlohmann::json&) override;
    nlohmann::json describe() const override;
    Metrics gpu() const;
    Metrics frameGpu() const;
    Metrics cpu() const;
    Metrics intervals() const;
    unsigned sampleWidth() const noexcept {return width_;}
    unsigned sampleHeight() const noexcept {return height_;}
    unsigned sampleFrames() const noexcept;
    double switchMs() const noexcept {return switchMs_;}
private:
    using Clock=std::chrono::steady_clock;
    std::vector<Scene> scenes_;
    std::string posePreset_, poseLabel_;
    bool showPoseToggle_=false, preservePathAcrossScenes_=false, studyChrome_=false;
    std::shared_ptr<const ExpressionPose> expression_;
    float expressionWeight_=1.F;
    std::uint64_t expressionRevision_=0;
    unsigned renderWidth_=1920, renderHeight_=1080;
    unsigned index_=~0u;
    bool cameraPending_=false, initialized_=false, preload_=false;
    bool frozen_=true,outline_=true,clean_=true,dynamicSupported_=false;
    unsigned path_=0,layer_=0;
    std::optional<unsigned> pathOverride_;
    std::optional<float> strengthOverride_;
    float strength_=1;
    double time_=0,switchMs_=0;
    std::uint64_t observed_=0,observedFrame_=0,boundary_=0;
    std::vector<double> gpu_,frameGpu_,cpu_,intervals_;
    unsigned width_=0,height_=0;
    bool reset_=true;
    Clock::time_point previous_{},switchStart_{};
    void resetSamples();
    void readExpression(const EditorContext&);
};

struct EditorPanelUi;
void drawStudyToolbar(EditorSession&,const EditorPanelUi&);
void registerNprStudy(EditorPluginRegistry&);
std::unique_ptr<IEditorPanel> makeStudyPanel(EditorSession&, NprStudy&);

}  // namespace azurerender
