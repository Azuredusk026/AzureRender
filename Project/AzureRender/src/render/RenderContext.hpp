#pragma once

// Keep projection helpers available to legacy host and scene consumers.
#include "render/CameraProjection.hpp"
#include "render/RenderDeviceContext.hpp"
#include "render/RenderFrameContext.hpp"
#include "render/RenderViewContext.hpp"
#include "render/SceneFrameData.hpp"
#include "render/SceneRendererCapabilities.hpp"

namespace azurerender {

// Source-compatible host adapter. Each field is stored once. New consumers
// take the narrowest layer and cannot retain a declaration board by copying us.
struct RenderContext : RenderDeviceContext, RenderViewContext, RenderFrameBindings {
    [[nodiscard]] const RenderDeviceContext& deviceContext() const & noexcept { return *this; }
    [[nodiscard]] const RenderViewContext& viewContext() const & noexcept { return *this; }
    [[nodiscard]] RenderFrameContext frameContext(RenderGraphBlackboard& board) const & noexcept {
        return {*this, board};
    }
    const RenderDeviceContext& deviceContext() const && = delete;
    const RenderViewContext& viewContext() const && = delete;
    RenderFrameContext frameContext(RenderGraphBlackboard&) const && = delete;
};

} // namespace azurerender
