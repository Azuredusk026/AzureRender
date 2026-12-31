#pragma once

#include <filesystem>
#include <memory>
#include <map>
#include <stdexcept>
#include <string>

namespace azurerender {
struct SceneDocument;
struct CameraViewDescriptor;

// A transient viewport sample. These immutable values never enter edit
// history, the authored scene, the runtime world or the project file.
struct SceneViewSample {
    std::shared_ptr<const SceneDocument> scene;
    std::shared_ptr<const CameraViewDescriptor> camera;
};

class ISceneViewSource {
public:
    virtual ~ISceneViewSource() = default;
    virtual SceneViewSample sceneSample() const = 0;
};

// Providers own their clocks and immutable samples. Only the selected
// provider supplies a scene and camera to the viewport.
class ScenePreviewModes {
public:
    void add(const std::string& package, ISceneViewSource& source) {
        if (package.empty() || !sources_.emplace(package,&source).second)
            throw std::invalid_argument("Missing or duplicate scene preview provider");
        if (active_.empty()) active_=package;
    }
    void select(const std::string& package) {
        if (!sources_.count(package)) throw std::invalid_argument("预览模式不可用，"+package);
        active_=package;
    }
    const std::string& active() const { return active_; }
    const auto& sources() const { return sources_; }
    ISceneViewSource* selected() const {
        auto it=sources_.find(active_);
        return it==sources_.end() ? nullptr : it->second;
    }
private:
    std::map<std::string,ISceneViewSource*> sources_;
    std::string active_;
};

struct Layered2DScene;
struct Layered2DState;
struct LayeredViewSample {
    std::shared_ptr<const Layered2DState> frame;
    double seconds = 0;
};

// An optional authoring source for the existing 2D workbench renderer.
// Only immutable samples cross into the host frame.
class ILayeredViewSource {
public:
    virtual ~ILayeredViewSource() = default;
    virtual std::shared_ptr<const Layered2DScene> bind(const std::filesystem::path&) = 0;
    virtual LayeredViewSample sample() const = 0;
    virtual void reused() noexcept {}
};
} // namespace azurerender
