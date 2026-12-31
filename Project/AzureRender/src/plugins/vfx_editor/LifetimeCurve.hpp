#pragma once
#include "ParticlePool.hpp"
#include "editor/plugins/EditorPluginUi.hpp"

namespace azurerender::vfx_editor {
struct CurveEditor {
    Pool draft;
    std::size_t index = 0;
    std::string texture;
    bool drag = false, moved = false;
    bool draw(const EditorPanelUi&,bool wide);
    bool layout(const EditorPanelUi&,bool wide);
};
}
