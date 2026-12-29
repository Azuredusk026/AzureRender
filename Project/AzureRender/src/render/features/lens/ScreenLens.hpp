#pragma once

#include "render/features/lens/ScreenLensSettings.hpp"
#include "render/UniversalResourceData.hpp"
#include <memory>

namespace azurerender {
class RenderGraph;
struct RenderContext;

// 每个视图的交换链世代持有一个实例。宿主回收当前帧槽后调度一次，
// 在所有引用该世代的提交结束后，先销毁镜头再释放场景视图。
class ScreenLens final {
public:
    explicit ScreenLens(const RenderContext& context);
    ~ScreenLens();

    void schedule(RenderGraph& graph, const SceneGraphResources& resources, const RenderContext& context,
                  const ScreenLensSettings& settings, float seconds, float nearPlane, float farPlane,
                  bool orthographic, bool flat);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace azurerender
