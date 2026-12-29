#pragma once

#include "StorySequencePreview.hpp"

namespace azurerender::narrative {
// A legacy seek evaluates both ends of an optional transition. No script
// context, mutable world or project-selected stage is needed.
std::shared_ptr<const Layered2DState> sampleLayeredPreview(
    const story::StoryDocument&, const Layered2DScene&, const StorySequencePreview::Cursor&);
} // namespace azurerender::narrative
