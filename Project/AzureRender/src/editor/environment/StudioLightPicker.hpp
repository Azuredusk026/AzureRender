#pragma once

#include "editor/environment/StudioLightPreview.hpp"
#include <functional>

namespace azurerender {

class EditorSession;
class StudioLightPicker final {
public:
    using Observe = std::function<void(const std::string&)>;
    explicit StudioLightPicker(bool srgb) : sheet_(srgb), preview_(srgb) {}
    void draw(EditorSession&, const SkySettings&, float dpi, const Observe&);

private:
    std::shared_ptr<StudioLightPreview> generator_ = std::make_shared<StudioLightPreview>();
    ui::PreviewImage sheet_, preview_;
    std::string group_;
    int page_ = 0;
    bool probes_ = true;
    float dragStartDegrees_ = 0.F;
    void popup(EditorSession&, const SkySettings&, float dpi, const Observe&);
    void preview(EditorSession&, const SkySettings&, const StudioLight&, float dpi, const Observe&);
};

} // namespace azurerender
