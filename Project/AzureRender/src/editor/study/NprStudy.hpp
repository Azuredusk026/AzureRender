#pragma once

#include "rhi/LocalRead.hpp"
#include "render/RenderSettings.hpp"

#include <chrono>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <vector>

namespace azurerender {
class EditorSession;
class EditorContext;
class EditRegistry;
struct NodeAnimationFrame;

// A project may opt in with a versioned, data-only study manifest.
// All choices belong to the editor session. Saving a level never writes these overrides.
class NprStudy {
public:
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
    bool enabled() const noexcept {return !scenes_.empty();}
    bool active() const noexcept {return index_<scenes_.size();}
    const Scene& current() const {return scenes_.at(index_);}
    const std::vector<Scene>& scenes() const noexcept {return scenes_;}
    unsigned index() const noexcept {return index_;}
    unsigned path() const noexcept {return path_;}
    unsigned layer() const noexcept {return layer_;}
    bool preload() const noexcept {return preload_;}
    const std::string& posePreset() const noexcept {return posePreset_;}
    const std::string& poseLabel() const noexcept {return poseLabel_;}
    unsigned renderWidth() const noexcept {return renderWidth_;}
    unsigned renderHeight() const noexcept {return renderHeight_;}
    bool frozen() const noexcept {return frozen_;}
    bool outline() const noexcept {return outline_;}
    bool cleanView() const noexcept {return active() && clean_;}
    bool dynamicSupported() const noexcept {return dynamicSupported_;}
    float strength() const noexcept {return strength_;}
    double time() const noexcept {return time_;}
    bool selectDocument(const EditorContext&);
    void synchronize(EditorSession&,bool dynamic,unsigned initialPath);
    void advance(double delta);
    void pose(std::vector<NodeAnimationFrame>&) const;
    void apply(RenderSettings&,const rhi::LocalReadReport&,
               std::optional<RenderSettings::RenderPath> previewPath = {});
    void preview(const nlohmann::json&);
    nlohmann::json describe() const;
    Metrics gpu() const;
    Metrics frameGpu() const;
    Metrics cpu() const;
    Metrics intervals() const;
    double switchMs() const noexcept {return switchMs_;}
private:
    using Clock=std::chrono::steady_clock;
    std::vector<Scene> scenes_;
    std::string posePreset_, poseLabel_;
    unsigned renderWidth_=1920, renderHeight_=1080;
    unsigned index_=~0u;
    bool cameraPending_=false, initialized_=false, preload_=false;
    bool frozen_=true,outline_=true,clean_=true,dynamicSupported_=false;
    unsigned path_=0,layer_=0;
    std::optional<unsigned> pathOverride_;
    float strength_=1;
    double time_=0,switchMs_=0;
    std::uint64_t observed_=0,observedFrame_=0,boundary_=0;
    std::vector<double> gpu_,frameGpu_,cpu_,intervals_;
    unsigned width_=0,height_=0;
    bool reset_=true;
    Clock::time_point previous_{},switchStart_{};
    void resetSamples();
};

void registerNprStudyOperations(EditRegistry&,EditorSession&);

}  // namespace azurerender
