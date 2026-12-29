#pragma once

#include "narrative/GameplayBindings.hpp"
#include "preview/SceneStagePreview.hpp"

namespace azurerender {
namespace story::source { struct Files; }
namespace narrative {

// The checker resolves handlers and verifies data. Only the runtime can
// execute handlers. Each host supplies its own adapter factories and catalog.
struct AuthoringBindings {
    EditorStageBindings stages;
    ImmediateHandlers native;

    void checkGameplay(const EditorContext&,const story::source::Files&,const NarrativeProgram&) const;
};
} // namespace narrative
} // namespace azurerender
