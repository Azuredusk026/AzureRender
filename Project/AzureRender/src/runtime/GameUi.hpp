#pragma once
#include "assets/Layered2DState.hpp"
#include <filesystem>
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
namespace Rml {class RenderInterface;}
namespace azurerender {
class GameUi {
public:
    GameUi(const std::filesystem::path& document, const std::filesystem::path& font, Rml::RenderInterface& renderer,
           std::shared_ptr<const Layered2DScene> preview = {});
    bool isPreview() const;
    ~GameUi();
    std::shared_ptr<const Layered2DScene> layers() const;
    Layered2DState& layeredState();
    void resize(int width, int height, float density);
    // Apply host values once on mount, before the first script tick and draw.
    void initializeText(const std::unordered_map<std::string, std::string>& values);
    void setText(const std::string& id, const std::string& text);
    using TextFields = std::unordered_map<std::string, std::string>;
    // Empty id formats a transcript without touching any onscreen caption.
    std::pair<std::string, unsigned> caption(const std::string& id, const std::string& source, const TextFields& fields);
    unsigned reveal(const std::string& id, double seconds, double speed);
    void setBox(const std::string& id, const std::array<double,4>& normalized);
    // A factor of one restores the original inline or stylesheet property.
    void setStyleFactor(const std::string& id, const std::string& property, double factor);
    bool playVideo(const std::string& id, const std::filesystem::path& path);
    void pauseVideo(const std::string& id, bool paused);
    std::string videoState(const std::string& id) const;
    // Repeat an authored RML child. The control identifiers gain a one-based
    // "-N" suffix. Its action remains bound to the same project input mapping.
    void repeatRows(const std::string& id, unsigned count);
    unsigned selectedRow(const std::string& id) const;
    void enablePreview();
    bool requestPreview();
    bool needsPreview() const;
    void completePreview(unsigned width, unsigned height, const std::uint8_t* rgba);
    const std::string& preview() const;
    bool setBitmap(const std::string& id, const std::string& encoded);
    void setImage(const std::string& id, const std::filesystem::path& image);
    std::string text(const std::string& id) const;
    std::string formValue(const std::string& id) const;
    void setFormValue(const std::string& id, const std::string& value);
    void setVisible(const std::string& id, bool visible);
    void setClass(const std::string& id, const std::string& name, bool enabled);
    void resetScroll(const std::string& id);
    bool scrollIntoView(const std::string& id);
    void focus(const std::string& id);
    std::array<float,4> bounds(const std::string& id) const;
    void setActionHandler(std::function<void(std::string)> handler);
    // Unclaimed viewport input, sampled once by the host in render pixels.
    // Wheel is cumulative so multiple fixed ticks can read the same event.
    struct ViewportPointer {
        double x = 0, y = 0, wheel = 0, aspect = 1;
        bool valid = false, down = false;
    };
    ViewportPointer viewportPointer() const;
    bool pointer(int x, int y, bool down);
    // Dispatch through the normal pointer path only if this control owns the hit.
    bool clickTarget(const std::string& id, int x, int y);
    bool wheel(int x, int y, float horizontal, float vertical);
    bool wantsPointer(int x,int y) const;
    void update(double delta);
    void render();
    bool wantsKeyboard() const;
    bool wantsNavigationKey(int key) const;
    bool key(int key, bool down, bool repeated = false);
    void character(char32_t value);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
