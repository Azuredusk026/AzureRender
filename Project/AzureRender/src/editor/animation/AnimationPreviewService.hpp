#pragma once

#include "animation/ExpressionPose.hpp"
#include "editor/EditorContext.hpp"
#include "editor/viewport/ViewportOverlayRegistry.hpp"
#include "runtime/AnimationStateMachine.hpp"
#include <functional>
#include <map>

namespace azurerender {

// Document-scoped preview state. A model inspection never starts a playback track.
class AnimationPreviewService {
public:
    struct Clip {
        std::string name;
        std::uint32_t index;
        bool loop;
    };
    struct Target {
        std::string name;
        std::uint32_t owner;
        std::size_t slot;
        float weight;
        std::string bindingName;
    };
    struct View {
        std::vector<Clip> clips;
        std::vector<Target> targets;
        bool configured = false, active = false, playing = false, loop = true;
        std::string state, previous;
        double time = 0, duration = 0, crossfade = .18, speed = 1;
        unsigned fps = 30, frame = 0, total = 0;
    };
    struct Form {
        std::string search, name = "Pose", exported;
        std::uint64_t exportSerial = 0;
        std::shared_ptr<const std::string> exportBytes;
    };

    View inspect(EditorContext&, const std::string& node, const NodeAnimationFrame* source = nullptr);
    bool active(const std::string& node) const { return tracks_.count(node) != 0; }
    void prepare(EditorContext&, const std::string& node, const NodeAnimationFrame* source);
    void seek(EditorContext&, const std::string& node, const std::string& state, double time,
              const std::string& previous = "", double crossfade = 0);
    static nlohmann::json sample(const EditorContext&, const std::string& node, const std::string& state,
                                 double time, const std::string& previous = "", double crossfade = 0);
    void play(EditorContext&, const std::string& node);
    void pause(const std::string& node);
    void clear(const std::string& node = "");
    void advance(EditorContext&, double delta);
    void configure(EditorContext&, const std::string& node, double speed, bool loop);
    void setFps(EditorContext&, const std::string& node, unsigned fps);
    void step(EditorContext&, const std::string& node, int frames);
    void reset(EditorContext&, const std::string& node);
    void setMorph(EditorContext&, const std::string& node, std::size_t index, double weight);
    void resetMorphs(EditorContext&, const std::string& node);
    using PreviewPose = std::shared_ptr<const ExpressionPose>;
    PreviewPose previewPose(const std::string& node) const;
    void setPreviewPose(EditorContext&, const std::string& node, PreviewPose pose, const NodeAnimationFrame* source);
    nlohmann::json expression(EditorContext&, const std::string& node, const std::string& name,
                              const NodeAnimationFrame* source = nullptr);
    Form& form() noexcept { return form_; }
    std::vector<ViewportOverlayLine> skeletonLines(EditorContext&);
    nlohmann::json describe() const;
    std::vector<NodeAnimationFrame> frames() const;
    using Restore = std::function<void(AnimationPreviewService&, EditorContext&)>;
    Restore checkpoint(EditorContext&, const std::string& node);

private:
    struct Binding;
    struct Track {
        std::shared_ptr<const Binding> binding;
        AnimationStateMachine machine;
        bool playing = false, loop = true, loopConfigured = false;
        double crossfade = .18, speed = 1;
        std::string previous;
        unsigned fps = 30;
        std::vector<float> morphOverrides;
        double duration() const;
        double position() const;
        unsigned totalFrames(double seconds) const;
        unsigned currentFrame(double time, double seconds) const;
        NodeAnimationFrame frame(const std::string& node, PreviewPose preview = {}) const;
        nlohmann::json describe() const;
        std::vector<float> weights(const NodeAnimationFrame& source) const;
        void seek(const std::string& state, double time, const std::string& previous, double fade);
    };
    std::map<std::string, Track> tracks_;
    // A host can supply its own looping clip without creating a timeline.
    std::map<std::string, PreviewPose> poses_;
    Form form_;
    std::uint64_t revision_ = 0, assetVersion_ = 0;
    std::string fingerprint_;
    std::string cachedNode_, cachedFailure_;
    Track cached_;
    void synchronize(EditorContext&);
    const Track& lookup(EditorContext&, const std::string& node);
    Track& activate(EditorContext&, const std::string& node, const NodeAnimationFrame* source = nullptr);
    static Track load(const EditorContext&, const std::string& node);
};

}  // namespace azurerender
