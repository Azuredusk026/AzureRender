#pragma once
#include "rhi/LocalRead.hpp"
#include "render/RenderSettings.hpp"
#include <filesystem>
#include <optional>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace azurerender {
class EditorSession;
class EditorContext;
struct NodeAnimationFrame;

// One optional project-owned view. The default leaves the viewport untouched.
struct ProjectView {
    struct Document { std::string file; std::filesystem::path path; };
    virtual ~ProjectView() = default;
    virtual const char* detailPanel() const noexcept { return ""; }
    virtual const char* layout() const noexcept { return ""; }
    virtual const char* reportKey() const noexcept { return ""; }
    virtual bool enabled() const noexcept { return false; }
    virtual bool active() const noexcept { return false; }
    virtual bool compactToolbar() const noexcept { return false; }
    bool studyChrome() const noexcept { return compactToolbar(); }
    virtual unsigned renderWidth() const noexcept { return 0; }
    virtual unsigned renderHeight() const noexcept { return 0; }
    virtual bool cleanView() const noexcept { return false; }
    virtual bool showsLocalLighting() const noexcept { return true; }
    virtual bool usesCreaseStrength() const noexcept { return true; }
    virtual std::vector<Document> preloadDocuments() const { return {}; }
    virtual bool selectDocument(const EditorContext&) { return false; }
    virtual void synchronize(EditorSession&,bool,unsigned) {}
    virtual void advance(double) {}
    virtual void pose(std::vector<NodeAnimationFrame>&) const {}
    virtual void apply(RenderSettings&,const rhi::LocalReadReport&,
                       std::optional<RenderSettings::RenderPath>,std::optional<float>) {}
    virtual void preview(const nlohmann::json&) {}
    virtual nlohmann::json describe() const { return {}; }
};
}
