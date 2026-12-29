#pragma once

#include "assets/Layered2DState.hpp"
#include "render/UniversalResourceData.hpp"
#include <filesystem>
#include <memory>

namespace azurerender {
struct RenderContext;
struct RenderSettings;
class RenderGraph;

// One resource layout and one generation of view attachments.
// The owner retires all GPU work before replacement or destruction.
class Layered2D final {
public:
    Layered2D(const RenderContext& context, std::shared_ptr<const Layered2DScene> scene,
              const std::filesystem::path& directory);
    ~Layered2D();
    bool matches(const std::shared_ptr<const Layered2DScene>& scene) const;
    // Called before scheduling a frame. Only the same asset's validated
    // parameter changes can reuse the live image bindings and emitter buffers.
    bool updateParameters(const std::shared_ptr<const Layered2DScene>& previous,
                          const std::shared_ptr<const Layered2DScene>& next) noexcept;
    void schedule(RenderGraph& graph, const SceneGraphResources& resources, const RenderContext& context,
                  const RenderSettings& settings, const Layered2DState& state, float seconds);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace azurerender
