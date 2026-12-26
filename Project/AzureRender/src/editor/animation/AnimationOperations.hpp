#pragma once

#include "editor/EditorSession.hpp"

namespace azurerender {

void registerAnimationOperations(EditRegistry&, EditorSession&);

// A host may already present a pose without an explicit timeline. A first edit
// starts from that visible sample, independently of how the host obtained it.
inline std::optional<NodeAnimationFrame> animationPreviewSource(EditorSession& session, const std::string& node) {
    if (session.animations().active(node)) return std::nullopt;
    for (auto& frame : session.animationFrames())
        if (frame.node == node) return std::move(frame);
    return std::nullopt;
}

inline AnimationPreviewService::View inspectAnimation(EditorSession& session, const std::string& node) {
    const auto source = animationPreviewSource(session, node);
    return session.animations().inspect(session.context(), node, source ? &*source : nullptr);
}

}  // namespace azurerender
